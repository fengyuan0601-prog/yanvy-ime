// SPDX-License-Identifier: BSD-3-Clause
// Unelevated public UI; explicit runas worker; protected extraction.
#include "install_registry.hpp"
#include "installer_ui.hpp"
#include <shellapi.h>
#include <sddl.h>
#include <objbase.h>
#include <shlobj.h>
#include "machine_store.hpp"
#include "package_integrity.hpp"
#include "installer_transaction.hpp"
#include "installer_startup.hpp"
#include "file_lease.hpp"
#include "user_cleanup_list.hpp"
#include <algorithm>
#include <set>

namespace {
#ifndef YANVY_PREVIEW_ONLY
// An earlier uninstall of this same build may have left exact package files
// that were briefly locked (and queued for deletion at restart). They are not
// an installation: no marker remains. Remove them now so a same-version
// reinstall does not fail with a package mismatch. Anything unknown, a link,
// or a directory that fails protection checks is left for the normal
// rejection path, which preserves it. A file still locked is moved into the
// protected transaction directory and queued for deletion there.
DWORD ClearUninstallLeftovers(const std::filesystem::path& machine,const yanvy::PackageManifest& manifest,
    const std::filesystem::path& scratch,bool& moved){
  std::error_code error;
  if(!std::filesystem::is_directory(machine,error)||error||std::filesystem::is_empty(machine,error)||error)return ERROR_SUCCESS;
  if(GetFileAttributesW((machine/L"YANVY-INSTALL-MARKER.txt").c_str())!=INVALID_FILE_ATTRIBUTES)return ERROR_SUCCESS;
  if(FAILED(yanvy::ValidateMachineRuntime(machine)))return ERROR_SUCCESS;
  const auto lower=[](std::wstring text){CharLowerBuffW(text.data(),DWORD(text.size()));return text;};
  std::set<std::wstring> known;
  for(const auto& file:manifest)known.insert(lower(file.relative.wstring()));
  for(const auto* name:yanvy::kCleanupRuntimeFiles)known.insert(lower(name));
  for(const auto* name:yanvy::kCleanupDataFiles)known.insert(lower(name));
  for(const auto* name:yanvy::kCleanupCacheFiles)known.insert(lower(name));
  std::vector<std::filesystem::path> files,directories;
  std::filesystem::recursive_directory_iterator it(machine,std::filesystem::directory_options::none,error),end;
  for(;!error&&it!=end;it.increment(error)){
    const auto path=it->path();const DWORD attributes=GetFileAttributesW(path.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return ERROR_SUCCESS;
    if(attributes&FILE_ATTRIBUTE_DIRECTORY){directories.push_back(path);continue;}
    if(!known.count(lower(path.lexically_relative(machine).wstring())))return ERROR_SUCCESS;
    files.push_back(path);
  }
  if(error)return ERROR_SUCCESS;
  unsigned serial=0;
  for(const auto& file:files){
    for(unsigned attempt=0;attempt<5&&!DeleteFileW(file.c_str());++attempt)Sleep(200);
    if(GetFileAttributesW(file.c_str())==INVALID_FILE_ATTRIBUTES)continue;
    const auto retired=scratch/(L"leftover-"+std::to_wstring(++serial));
    if(!MoveFileExW(file.c_str(),retired.c_str(),0))return ERROR_SHARING_VIOLATION;
    moved=true;MoveFileExW(retired.c_str(),nullptr,MOVEFILE_DELAY_UNTIL_REBOOT);
  }
  std::sort(directories.begin(),directories.end(),[](const auto& a,const auto& b){return a.wstring().size()>b.wstring().size();});
  for(const auto& directory:directories)RemoveDirectoryW(directory.c_str());
  return ERROR_SUCCESS;
}
int Worker(HINSTANCE instance,bool uninstall,const std::filesystem::path& target,uint32_t schema){
  if(!IsUserAnAdmin())return ERROR_ELEVATION_REQUIRED;
  if(!yanvy::ValidInstallPath(target))return 10;
  if(schema>=ime::kSchemaCount)return 10;
  if(uninstall&&(target!=yanvy::ModuleDir()||FAILED(yanvy::ValidateMachineRuntime(target))))return 41;
  // Authoritative downgrade check: the public UI checks too, but the worker
  // can be started directly. Same build is a repair; newer builds upgrade.
  if(!uninstall&&yanvy::CheckRegisteredInstallOrder(yanvy::kRuntimeDirectory))return int(yanvy::kDowngradeRefused);
  const auto machine=uninstall?target:yanvy::MachineRuntimeRoot(yanvy::kRuntimeDirectory);
  if(!uninstall&&FAILED(yanvy::PrepareMachineRuntime(machine)))return 41;
  yanvy::FileLease transaction;
  const auto lock_path=yanvy::MachineTransactionLockPath();
  if(lock_path.empty())return 41;
  const DWORD locked=transaction.AcquireProtected(lock_path);
  if(locked)return int(locked==ERROR_SHARING_VIOLATION?ERROR_BUSY:locked);
  yanvy::RemoveStaleTransactionDirectories();
  // Elevated executables and NSIS scratch files require protected ancestors,
  // not merely a protected child underneath a user-writable TEMP directory.
  GUID unique{};wchar_t name[40]{};
  if(FAILED(CoCreateGuid(&unique))||!StringFromGUID2(unique,name,40))return 40;
  auto temporary=yanvy::MachineRuntimeRoot(L"txn-"+std::wstring(name+1,36));
  if(FAILED(yanvy::PrepareMachineRuntime(temporary)))return 41;
  struct RemoveTemp{
    std::filesystem::path path;
    bool prune_root=false,after_restart=false,holds_leftovers=false;
    ~RemoveTemp(){
      DeleteFileW((path/yanvy::kTransactionActiveFile).c_str());
      if(!RemoveDirectoryW(path.c_str())&&holds_leftovers)MoveFileExW(path.c_str(),nullptr,MOVEFILE_DELAY_UNTIL_REBOOT);
      if(prune_root){
        const auto root=path.parent_path();
        if(!RemoveDirectoryW(root.c_str())&&after_restart)
          MoveFileExW(root.c_str(),nullptr,MOVEFILE_DELAY_UNTIL_REBOOT);
      }
    }
  } remove_temp{temporary};
  {
    const HANDLE active=CreateFileW((temporary/yanvy::kTransactionActiveFile).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(active==INVALID_HANDLE_VALUE)return 40;
    CloseHandle(active);
  }
  // This flag is set only by this worker after comparing the existing runtime
  // with the manifest embedded in THIS installer, never its BUILD-INFO.json.
  if(!SetEnvironmentVariableW(L"YANVY_REPAIR_VERIFIED",L"0"))return 40;
  if(!uninstall){
    yanvy::PackageManifest manifest;if(!yanvy::LoadPackageManifest(instance,manifest))return 40;
    // A past uninstall may have left exact files and queued them (and this
    // directory) for deletion at restart. Clear the leftovers first: if one is
    // still locked, keep its restart deletion and ask for a restart. Only then
    // cancel the queued deletions, so they cannot remove the new files.
    const DWORD leftovers=ClearUninstallLeftovers(machine,manifest,temporary,remove_temp.holds_leftovers);
    if(leftovers)return int(leftovers);
    if(FAILED(yanvy::CancelPendingDeletesUnder(machine)))return 40;
    const auto destination=yanvy::InspectPackageDestination(machine,manifest,false);
    if(destination==yanvy::PackageDestination::rejected)return yanvy::kPackageMismatch;
    if(destination==yanvy::PackageDestination::reusable){
      std::error_code inspect_error;
      const auto uninstaller=machine/L"Uninstall-core.exe";
      const bool present=std::filesystem::exists(uninstaller,inspect_error);
      if(inspect_error||(present&&(!std::filesystem::is_regular_file(uninstaller,inspect_error)||inspect_error))||!yanvy::PackagePathWithoutReparse(uninstaller))return yanvy::kPackageMismatch;
      if(!SetEnvironmentVariableW(L"YANVY_REPAIR_VERIFIED",L"1"))return 40;
    }
  }
  std::error_code error;
  if(!SetEnvironmentVariableW(L"TEMP",temporary.c_str())||!SetEnvironmentVariableW(L"TMP",temporary.c_str())||
      !SetEnvironmentVariableW(L"YANVY_SETUP_TEMP_READY",L"1"))return 40;
  auto schema_text=std::to_wstring(schema);if(!SetEnvironmentVariableW(L"YANVY_SETUP_SCHEMA",schema_text.c_str()))return 40;
  if(!uninstall&&!SetEnvironmentVariableW(L"YANVY_DATA_LOCATION",target.c_str()))return 40;
  std::filesystem::path payload;
  if(uninstall){
    const auto core=target/L"Uninstall-core.exe";
    payload=temporary/L"Uninstall-core.exe";
    if(!std::filesystem::is_regular_file(core,error)||!CopyFileW(core.c_str(),payload.c_str(),TRUE))return 40;
  }
  else{
    auto resource=FindResourceW(instance,MAKEINTRESOURCEW(101),RT_RCDATA);
    if(!resource)return 40;
    auto bytes=LockResource(LoadResource(instance,resource));DWORD size=SizeofResource(instance,resource);
    if(!bytes||!size)return 40;
    payload=temporary/L"payload.exe";HANDLE output=CreateFileW(payload.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr);
    if(output==INVALID_HANDLE_VALUE)return 40;
    DWORD written=0;bool ok=WriteFile(output,bytes,size,&written,nullptr)&&written==size;CloseHandle(output);
    if(!ok){DeleteFileW(payload.c_str());return 40;}
  }
  // NSIS /D must be last and unquoted, even when the path contains spaces.
  std::wstring command=L"\""+payload.wstring()+L"\" /S";
  if(!uninstall)command+=L" /D="+machine.wstring();
  else command+=L" _?="+target.wstring(); // The protected copy runs with the original installation directory.
  STARTUPINFOW start{sizeof(start)};PROCESS_INFORMATION process{};DWORD code=40;
  if(CreateProcessW(payload.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,temporary.c_str(),&start,&process)){
    CloseHandle(process.hThread);WaitForSingleObject(process.hProcess,INFINITE);GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hProcess);
  }
  DeleteFileW(payload.c_str());
  remove_temp.prune_root=uninstall&&(code==0||code==3010);
  remove_temp.after_restart=code==3010;
  // Signed-in accounts other than the one running the UI may also start this
  // removed build at login. Their loaded profiles get the same exact cleanup.
  if(remove_temp.prune_root||(uninstall&&code==33))yanvy::RemoveLoadedProfileRunEntries(target);
  if(remove_temp.prune_root){
    transaction.Release();
    // DeleteFile cannot remove a marker acquired by another process with
    // our exclusive share mode after releasing this worker's handle.
    DeleteFileW(lock_path.c_str());
  }
  return int(code);
}

// User-selected data paths are processed only with the original medium token.
// This payload contains dictionaries/documents, never an executable or DLL.
int DataWorker(HINSTANCE instance,const std::filesystem::path& target,bool cleanup){
  if(const DWORD permission=yanvy::InstallerUserPermission())return int(permission);
  if(!yanvy::ValidInstallPath(target))return 10;
  if(cleanup){
    // Even a directly invoked cleanup worker must not remove data committed by
    // another setup. The machine transaction marker is administrators-only, so
    // an ordinary user cannot hold it; an active elevated transaction is seen
    // through its protected scratch directory and postpones the cleanup.
    const auto store=yanvy::MachineStoreRoot();
    if(store.empty())return ERROR_ACCESS_DENIED;
    if(yanvy::MachineTransactionActive())return ERROR_BUSY;
    wchar_t registered[32768]{};DWORD length=sizeof(registered);
    const LSTATUS read=yanvy::ReadInstallLocation(registered,length);
    if(read==ERROR_SUCCESS){
      const auto runtime=std::filesystem::path(registered);
      if(FAILED(yanvy::ValidateMachineRuntime(runtime)))return ERROR_ACCESS_DENIED;
      const auto metadata=runtime/L"installation.ini";const DWORD attributes=GetFileAttributesW(metadata.c_str());
      if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return ERROR_ACCESS_DENIED;
      wchar_t selected[32768]{};GetPrivateProfileStringW(L"paths",L"data_root",L"",selected,DWORD(std::size(selected)),metadata.c_str());
      const auto data=selected[0]?std::filesystem::path(selected):runtime;
      if(!yanvy::PlainLocalPath(data)||yanvy::InstallationReferencesData(target,data))return ERROR_BUSY;
    }else if(read!=ERROR_FILE_NOT_FOUND&&read!=ERROR_PATH_NOT_FOUND)return int(read);
  }
  if(!cleanup){
    yanvy::PackageManifest manifest;if(!yanvy::LoadPackageManifest(instance,manifest))return 40;
    const auto destination=yanvy::InspectPackageDestination(target,manifest,true);
    if(destination==yanvy::PackageDestination::rejected)return yanvy::kPackageMismatch;
    // No ownership of existing files is acquired: a later UAC cancellation or
    // registration failure must never invoke this attempt's data rollback.
    if(destination==yanvy::PackageDestination::reusable)return yanvy::kDataReused;
  }
  auto resource=FindResourceW(instance,MAKEINTRESOURCEW(103),RT_RCDATA);
  if(!resource)return 40;
  auto bytes=LockResource(LoadResource(instance,resource));DWORD size=SizeofResource(instance,resource);
  if(!bytes||!size)return 40;
  wchar_t temp[32768]{};DWORD n=GetTempPathW(DWORD(std::size(temp)),temp);
  if(!n||n>=std::size(temp))temp[0]=0;
  GUID id{};wchar_t name[40]{};
  if(FAILED(CoCreateGuid(&id))||!StringFromGUID2(id,name,40))return 40;
  const auto leaf=std::wstring(L"YANVY-Data-")+name;
  const auto sid=yanvy::UserSid();
  PSECURITY_DESCRIPTOR descriptor=nullptr;
  if(sid.empty()||!ConvertStringSecurityDescriptorToSecurityDescriptorW(
      (L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;"+sid+L")").c_str(),SDDL_REVISION_1,&descriptor,nullptr))
    return yanvy::kSetupTempUnavailable;
  struct FreeDescriptor{HLOCAL value;~FreeDescriptor(){LocalFree(value);}} free_descriptor{descriptor};
  SECURITY_ATTRIBUTES security{sizeof(security),descriptor,FALSE};
  const auto make_transaction=[&](const std::filesystem::path& parent) {
    const auto path=parent/leaf;
    return !parent.empty()&&yanvy::ValidInstallPath(path)&&CreateDirectoryW(path.c_str(),&security)
        ? path : std::filesystem::path{};
  };
  auto transaction=make_transaction(std::filesystem::path(temp).lexically_normal());
  if(transaction.empty()){
    PWSTR local=nullptr;
    if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local))){
      const auto fallback=std::filesystem::path(local)/L"Temp";
      CoTaskMemFree(local);
      if(yanvy::ValidInstallPath(fallback/leaf)&&
          (CreateDirectoryW(fallback.c_str(),nullptr)||GetLastError()==ERROR_ALREADY_EXISTS))
        transaction=make_transaction(fallback);
    }
  }
  if(transaction.empty())return yanvy::kSetupTempUnavailable;
  struct ScratchDirectory{
    std::filesystem::path path;
    HANDLE handle;
    ~ScratchDirectory(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);RemoveDirectoryW(path.c_str());}
  } scratch{transaction,CreateFileW(transaction.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
      nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
  if(scratch.handle==INVALID_HANDLE_VALUE||!SetEnvironmentVariableW(L"TEMP",transaction.c_str())||
      !SetEnvironmentVariableW(L"TMP",transaction.c_str()))return yanvy::kSetupTempUnavailable;
  auto payload=transaction/L"data.exe";
  HANDLE output=CreateFileW(payload.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr);
  if(output==INVALID_HANDLE_VALUE)return 40;
  DWORD written=0;bool ok=WriteFile(output,bytes,size,&written,nullptr)&&written==size;CloseHandle(output);
  DWORD code=40;
  if(ok){
    std::wstring command=L"\""+payload.wstring()+L"\" /S"+(cleanup?std::wstring(L" /CLEANUP"):std::wstring())+L" /D="+target.wstring();
    STARTUPINFOW start{sizeof(start)};PROCESS_INFORMATION process{};
    if(CreateProcessW(payload.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,transaction.c_str(),&start,&process)){
      CloseHandle(process.hThread);WaitForSingleObject(process.hProcess,INFINITE);GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hProcess);
    }
  }
  DeleteFileW(payload.c_str());return int(code);
}
#endif
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
  // The public installer usually runs from a download folder and launches an
  // elevated copy of itself. Restrict every later bare-name DLL load to
  // System32 before any other work (static imports are KnownDLLs, delay-loaded
  // or SxS-redirected; see CMakeLists.txt).
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
  HRESULT initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(initialized))return 1;
  int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);int result=1;
  if(args){
    const std::wstring option=count>1?args[1]:L"";
    if(option==L"--render-preview"&&count==5)result=yanvy::RenderInstaller(instance,args[2],UINT(_wtoi(args[3])),_wtoi(args[4]));
    else if(option==L"--check-path"&&count==3)result=yanvy::ValidInstallPath(args[2])?0:10;
    else if(option==L"--check-fallback"&&count==2){
      auto home=std::filesystem::path(L"C:\\Users\\Example\\AppData\\Local");
      const auto current=std::filesystem::path(L"D:\\YANVY")/yanvy::kRuntimeDirectory;
      const auto previous=std::filesystem::path(L"D:\\YANVY")/yanvy::kVersion;
      result=(current!=previous&&yanvy::VersionDirectoryName(current.filename().wstring())&&
          yanvy::SelectDefaultInstall(home)==home/L"Programs"/L"YANVY"/yanvy::kRuntimeDirectory&&
          yanvy::ResolveInstallPath(current)==current&&yanvy::ResolveInstallPath(previous)==current&&
          yanvy::ResolveInstallPath(L"D:\\YANVY\\0.1.0-rc.4")==current&&
          yanvy::ResolveInstallPath(L"D:\\YANVY")==current&&
          yanvy::ResolveInstallPath(L"D:\\apps")==std::filesystem::path(L"D:\\apps\\YANVY")/yanvy::kRuntimeDirectory)?0:1;
    }
#ifndef YANVY_PREVIEW_ONLY
    else if(option==L"--worker-prepare-data"&&count==3)result=DataWorker(instance,args[2],false);
    else if(option==L"--worker-cleanup-data"&&count==3)result=DataWorker(instance,args[2],true);
    else if(option==L"--worker-install"&&count==4&&wcslen(args[3])==1&&args[3][0]>=L'0'&&args[3][0]<L'0'+ime::kSchemaCount)result=Worker(instance,false,args[2],uint32_t(args[3][0]-L'0'));
    else if(option==L"--worker-uninstall"&&count==3)result=Worker(instance,true,args[2],1);
#endif
    // Interface check only: the refusal page and its diagnostics window,
    // without inspecting or changing any installation.
    else if(option==L"--preview-failure"&&count==2)result=yanvy::InstallerUI(instance,false,true,show,yanvy::kDowngradeRefused);
    else if((option.empty()&&count==1)||((option==L"--preview"||option==L"--desktop-ui")&&count==2)){
#ifdef YANVY_PREVIEW_ONLY
      result=yanvy::InstallerUI(instance,false,true,show);
#else
      bool installer=FindResourceW(instance,MAKEINTRESOURCEW(101),RT_RCDATA)!=nullptr;
      DWORD startup_error=0;
      if(option!=L"--preview"){
        startup_error=yanvy::InstallerUserPermission();
        yanvy::InstallerToken token;
        if(startup_error==ERROR_ELEVATION_REQUIRED&&option!=L"--desktop-ui"&&
            SUCCEEDED(yanvy::ReadInstallerToken(GetCurrentProcess(),token))&&token.elevated){
          wchar_t file[32768]{};const DWORD length=GetModuleFileNameW(nullptr,file,DWORD(std::size(file)));
          const HRESULT opened=length&&length<std::size(file)?yanvy::OpenInstallerOnDesktop(file):E_FAIL;
          if(SUCCEEDED(opened)){LocalFree(args);CoUninitialize();return 0;}
        }
      }
      result=yanvy::InstallerUI(instance,!installer,option==L"--preview",show,startup_error);
#endif
    }
    LocalFree(args);
  }
  CoUninitialize();return result;
}
