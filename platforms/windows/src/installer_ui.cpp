// SPDX-License-Identifier: BSD-3-Clause
// The public setup UI stays unelevated. Only an explicit install/uninstall
// action starts the elevated, embedded offline transaction.
#include "install_registry.hpp"
#include "installer_ui.hpp"
#include "appearance.hpp"
#include "ui_controls.hpp"
#include "machine_store.hpp"
#include "installer_diagnostics.hpp"
#include "user_cleanup.hpp"
#include "broker_upgrade.hpp"
#include "package_integrity.hpp"
#include "installer_transaction.hpp"
#include "file_lease.hpp"
#include "local_learning.hpp"
#include "installer_startup.hpp"
#include <commctrl.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>

namespace yanvy {
bool ValidInstallPath(const std::filesystem::path& path){
  const auto text=path.wstring();
  if(text.size()<6||text.size()>200||text.find_first_of(L"\"\r\n\t/*?<>|")!=std::wstring::npos)return false;
  if(!((text[0]>=L'A'&&text[0]<=L'Z')||(text[0]>=L'a'&&text[0]<=L'z'))||text[1]!=L':'||text[2]!=L'\\')return false;
  auto drive=path.root_path().wstring();UINT drive_type=GetDriveTypeW(drive.c_str());
  if(drive_type==DRIVE_REMOTE||drive_type==DRIVE_CDROM)return false;
  if(text.find(L':',2)!=std::wstring::npos||text.back()==L' '||text.back()==L'.')return false;
  if(path.lexically_normal()!=path||!path.has_filename())return false;
  for(auto part:path.relative_path())if(part==L".."||part==L"."||part.wstring().back()==L' '||part.wstring().back()==L'.')return false;
  for(auto parent=path;!parent.empty();parent=parent.parent_path()){
    auto attributes=GetFileAttributesW(parent.c_str());
    if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
    if(parent==parent.root_path())break;
  }
  return true;
}
namespace {
DWORD ReadPreviousInstallation(std::filesystem::path& runtime,std::filesystem::path& data){
  runtime.clear();data.clear();wchar_t previous[32768]{};DWORD bytes=sizeof(previous);
  const LSTATUS read=yanvy::ReadInstallLocation(previous,bytes);
  if(read==ERROR_FILE_NOT_FOUND||read==ERROR_PATH_NOT_FOUND)return ERROR_SUCCESS;
  if(read!=ERROR_SUCCESS)return DWORD(read);
  runtime=std::filesystem::path(previous);data=SUCCEEDED(ValidateMachineRuntime(runtime))?InstalledDataRoot(runtime):runtime;
  return ERROR_SUCCESS;
}
std::filesystem::path DefaultInstall(){
  PWSTR local=nullptr;std::filesystem::path result;
  if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local))){result=SelectDefaultInstall(std::filesystem::path(local));CoTaskMemFree(local);}
  return result;
}
// The first marker line names the release that wrote a dictionary folder.
bool DataMarkerRelease(const std::filesystem::path& root,const std::wstring& release){
  HANDLE file=CreateFileW((root/L"YANVY-INSTALL-MARKER.txt").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  if(file==INVALID_HANDLE_VALUE)return false;
  char buffer[257]{};DWORD count=0;const bool read=ReadFile(file,buffer,256,&count,nullptr)!=FALSE;CloseHandle(file);
  if(!read)return false;
  std::string line(buffer,count);line=line.substr(0,line.find('\n'));if(!line.empty()&&line.back()=='\r')line.pop_back();
  return line=="YANVY "+std::string(release.begin(),release.end());
}
// Installer phases with a known order drive a determinate progress bar. Each
// phase owns a fixed span; inside it the bar eases toward the span's end and
// never reaches it until the phase really completes.
struct PhaseSpan { float start,end,seconds; };
constexpr int primary_id=101,secondary_id=102,browse_id=103,notes_id=104,settings_id=105,remove_learning_id=106;
struct View {
  FileLease transaction;
  HINSTANCE instance{};HWND window{},primary{},secondary{},browse{},notes{},settings{},heading{},status_control{},path_control{},learning_choice{};
  float shown=0;ULONGLONG phase_started=0;
  HWND schema_box{};uint32_t schema=1;
  UINT dpi=96;int page=0;bool uninstall=false,preview=false;DWORD result=0;HANDLE worker=nullptr;
  enum class Stage { none, prepare_data, machine, enable_user, stop_legacy, apply_schema, verify_broker, cleanup_data };
  Stage stage=Stage::none;bool data_prepared=false,configuration_failed=false,show_diagnostics=false;
  DWORD machine_result=0;
  bool startup_blocked=false,remove_learning=false;
  std::filesystem::path learning_root;
  bool learning_snapshot=false;
  bool HasLearning()const{return learning_snapshot;}
  void InspectLearning(){
    if(learning_root.empty())return;
    LocalLearning learning(learning_root);
    std::error_code error;
    learning_snapshot=std::filesystem::is_regular_file(learning.File(),error)&&!error;
    if(learning_snapshot){
      try{learning_snapshot=!learning.Entries().empty();}catch(...){/* Still offer removal of damaged data. */}
    }
  }
  DWORD cleanup_result=0;bool cleanup_done=false;
  InstallerPhase diagnostic_phase=InstallerPhase::unknown;
  InstallerPhase configuration_phase=InstallerPhase::unknown;
  std::filesystem::path previous_install,previous_data,uninstall_data;
  UpgradeBrokerSnapshot upgrade_broker;
  bool broker_checked=false,old_broker_stopped=false;
  HFONT body{},caption_font{},headline{},brand{},strong{};HICON icon{};ULONG_PTR graphics{};
  HBRUSH white=CreateSolidBrush(Canvas()),card=CreateSolidBrush(RGB(255,255,255));
  std::filesystem::path target=DefaultInstall();std::wstring status;
  View(){Gdiplus::GdiplusStartupInput input;input.SuppressExternalCodecs=TRUE;Gdiplus::GdiplusStartup(&graphics,&input,nullptr);}
  ~View(){ClearFonts();DeleteObject(white);DeleteObject(card);if(worker)CloseHandle(worker);if(graphics)Gdiplus::GdiplusShutdown(graphics);}
  int D(int n)const{return MulDiv(n,int(dpi),96);}
  bool NeedsDiagnostic()const{return page==3||configuration_failed||cleanup_result!=0||machine_result==33;}
  RECT R(int l,int t,int r,int b)const{return {D(l),D(t),D(r),D(b)};}
  void ClearFonts(){for(auto font:{body,caption_font,headline,brand,strong})if(font)DeleteObject(font);}
#include "installer_surface.hpp"
  void Browse(){
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return;
    dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_DONTADDTORECENT);dialog->SetTitle(L"选择词库目录（可复用本安装包的完整词库）");
    auto parent=target.parent_path().parent_path();Microsoft::WRL::ComPtr<IShellItem> start;if(SUCCEEDED(SHCreateItemFromParsingName(parent.c_str(),nullptr,IID_PPV_ARGS(&start))))dialog->SetFolder(start.Get());
    if(SUCCEEDED(dialog->Show(window))){Microsoft::WRL::ComPtr<IShellItem> item;PWSTR value=nullptr;
      if(SUCCEEDED(dialog->GetResult(&item))&&SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&value))){auto selected=std::filesystem::path(value);CoTaskMemFree(value);
        std::error_code error;const bool empty=std::filesystem::is_empty(selected,error)&&!error;
        PackageManifest manifest;const bool reusable=!empty&&LoadPackageManifest(instance,manifest)&&InspectPackageDestination(selected,manifest,true)==PackageDestination::reusable;
        selected=ResolveSelectedInstallPath(selected,empty,reusable);
        if(ValidInstallPath(selected)){target=selected;status=L"可直接修改上方完整路径；设置和缓存单独保存。";}else status=L"请选择本地普通文件夹，不使用网络路径或链接。";Refresh();}}
  }
  std::filesystem::path Runtime()const{return uninstall?ModuleDir():MachineRuntimeRoot(kRuntimeDirectory);}
  std::filesystem::path Self()const{wchar_t path[32768]{};GetModuleFileNameW(nullptr,path,32768);return path;}
  static InstallerPhase UserPhase(Stage step){
    switch(step){
      case Stage::enable_user:return InstallerPhase::user_profile;
      case Stage::stop_legacy:return InstallerPhase::cleanup;
      case Stage::apply_schema:return InstallerPhase::user_scheme;
      case Stage::verify_broker:return InstallerPhase::broker_readiness;
      default:return InstallerPhase::user_configuration;
    }
  }
  void ConfigurationFailed(DWORD code,InstallerPhase phase){
    if(configuration_failed)return;
    configuration_failed=true;
    result=code?code:ERROR_GEN_FAILURE;
    configuration_phase=phase;
  }
  PhaseSpan Span()const{
    if(uninstall)return stage==Stage::machine?PhaseSpan{0.f,.9f,8.f}:PhaseSpan{.9f,.98f,2.f};
    switch(stage){
      case Stage::prepare_data:return {0.f,.22f,4.f};
      case Stage::machine:return {.22f,.70f,12.f};
      case Stage::enable_user:return {.70f,.78f,2.f};
      case Stage::stop_legacy:return {.78f,.84f,2.f};
      case Stage::apply_schema:return {.84f,.90f,2.f};
      case Stage::verify_broker:return {.90f,.98f,8.f};
      default:return {shown,shown,1.f};
    }
  }
  void BeginPhase(Stage next){
    stage=next;page=1;phase_started=GetTickCount64();
    if(window){SetTimer(window,1,200,nullptr);SetTimer(window,2,33,nullptr);}
  }
  void Animate(){
    if(page!=1){KillTimer(window,2);return;}
    const auto span=Span();const float elapsed=float(GetTickCount64()-phase_started)/1000.f;
    const float target=span.start+(span.end-span.start)*(1.f-std::exp(-elapsed/span.seconds));
    if(target>shown)shown+=(target-shown)*.18f;
    RECT bar=R(276,356,748,396);InvalidateRect(window,&bar,FALSE);
  }
  void PreviewStep(){
    const Stage order[]={Stage::prepare_data,Stage::machine,Stage::enable_user,Stage::stop_legacy,Stage::apply_schema,Stage::verify_broker,Stage::none};
    Stage next=Stage::none;
    if(!uninstall)for(size_t i=0;i+1<std::size(order);++i)if(order[i]==stage){next=order[i+1];break;}
    if(next==Stage::none){KillTimer(window,3);KillTimer(window,2);stage=Stage::none;page=2;shown=1.f;status=L"界面预览完成：未执行安装。";Refresh();return;}
    BeginPhase(next);KillTimer(window,1);Refresh();
  }
  bool Spawn(const std::filesystem::path& executable,const std::wstring& arguments,Stage next){
    if(next!=Stage::cleanup_data)diagnostic_phase=next==Stage::prepare_data?InstallerPhase::data_prepare:UserPhase(next);
    std::wstring command=L"\""+executable.wstring()+L"\" "+arguments;
    STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};
    if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,executable.parent_path().c_str(),&startup,&process))return false;
    CloseHandle(process.hThread);worker=process.hProcess;BeginPhase(next);Refresh();return true;
  }
  bool StartMachine(){
    diagnostic_phase=uninstall?InstallerPhase::uninstall:InstallerPhase::machine_install;
    auto exe=Self();std::wstring arguments=std::wstring(uninstall?L"--worker-uninstall ":L"--worker-install ")+L"\""+target.wstring()+L"\"";
    if(!uninstall){
      arguments+=L" "+std::to_wstring(schema);
      if(upgrade_broker.pid){
        for(unsigned version=kBrokerVersion;version>=kFirstCompatibleBroker;--version){
          const UpgradeBrokerObjects previous_objects{ObjectNameForVersion(L"Local\\Broker-",version),
              ObjectNameForVersion(L"Local\\Stop-",version),ObjectNameForVersion(L"\\\\.\\pipe\\",version)};
          if(StopCapturedUpgradeBroker(upgrade_broker,previous_install,Runtime(),previous_objects,1000)==S_OK){
            old_broker_stopped=true;break;
          }
        }
      }
    }
    SHELLEXECUTEINFOW launch{sizeof(launch)};launch.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
    launch.hwnd=window;launch.lpVerb=L"runas";launch.lpFile=exe.c_str();launch.lpParameters=arguments.c_str();launch.nShow=SW_HIDE;
    if(!ShellExecuteExW(&launch))return false;
    if(!launch.hProcess){SetLastError(ERROR_GEN_FAILURE);return false;}
    worker=launch.hProcess;BeginPhase(Stage::machine);status=uninstall?L"正在卸载系统组件…":L"正在安装受保护的系统组件…";Refresh();return true;
  }
  // A same-release dictionary folder whose uninstall cleanup was interrupted
  // (a briefly locked file) keeps its marker and some exact files. It is not
  // reusable, so preparing data would fail with a package mismatch. Finish the
  // exact, ordinary-user cleanup first; unknown files are still preserved and
  // a folder referenced by the registered installation is never touched.
  void ClearDataLeftover(){
    std::error_code error;
    if(!std::filesystem::is_directory(target,error)||error||!DataMarkerRelease(target,kVersion))return;
    if(!previous_data.empty()&&(SameMachinePath(previous_data,target)||InstallationReferencesData(target,previous_data)))return;
    PackageManifest manifest;
    if(!LoadPackageManifest(instance,manifest)||InspectPackageDestination(target,manifest,true)!=PackageDestination::rejected)return;
    CleanupUserInstallation(target,true);
  }
  void Start(){
    if(preview){
      // Walk through the real phase sequence (and progress spans) without
      // running any worker, so the progress page can be checked visually.
      shown=0;status=L"界面预览：演示进度，不执行安装，也不更改系统输入法。";
      BeginPhase(uninstall?Stage::machine:Stage::prepare_data);KillTimer(window,1);SetTimer(window,3,1400,nullptr);Refresh();return;
    }
    if(const DWORD permission=InstallerUserPermission()){startup_blocked=true;diagnostic_phase=InstallerPhase::startup;Fail(permission);return;}
    // A retry can select a different path. Cleanup ownership never transfers
    // from a previous failed attempt to the newly selected directory.
    configuration_failed=false;data_prepared=false;result=0;machine_result=0;cleanup_result=0;cleanup_done=false;broker_checked=false;diagnostic_phase=InstallerPhase::unknown;configuration_phase=InstallerPhase::unknown;shown=0;
    if(!uninstall){
      std::wstring installed;
      if(CheckRegisteredInstallOrder(kRuntimeDirectory,&installed)==kDowngradeRefused){
        diagnostic_phase=InstallerPhase::startup;result=kDowngradeRefused;
        status=L"已安装更新的言舟 "+installed+L"，不能用旧版本 "+kVersion+L" 覆盖。如需改用此版本，请先卸载当前版本。";
        page=3;Refresh();return;
      }
    }
    if(!ValidInstallPath(target)){diagnostic_phase=InstallerPhase::destination;result=10;status=L"位置无效：请选择本地普通文件夹。";page=3;Refresh();return;}
    const auto root=UserDataRoot();
    if(root.empty()||!PlainLocalPath(root)){Fail(ERROR_CANT_ACCESS_FILE);return;}
    std::error_code error;std::filesystem::create_directories(root,error);
    if(error){Fail(ERROR_ACCESS_DENIED);return;}
    const DWORD locked=transaction.Acquire(root/L"setup.lock");if(locked){Fail(locked);return;}
    if(!uninstall){const DWORD read=ReadPreviousInstallation(previous_install,previous_data);if(read){Fail(read);return;}}
    if(!uninstall)ClearDataLeftover();
    if(uninstall)uninstall_data=InstalledDataRoot(Runtime());
    if(!uninstall){const HRESULT captured=CaptureUpgradeBroker(previous_install,Runtime(),upgrade_broker);if(FAILED(captured)){Fail(DWORD(captured));return;}}
    status=uninstall?L"正在卸载系统组件…":L"正在准备所选位置的离线词库…";
    if(uninstall){
      remove_learning=HasLearning()&&SendMessageW(learning_choice,BM_GETCHECK,0,0)==BST_CHECKED;
      UpgradeBrokerSnapshot current;
      if(SUCCEEDED(ValidateMachineRuntime(Runtime()))&&CaptureUpgradeBroker(Runtime(),Runtime(),current)==S_OK)
        StopCapturedUpgradeBroker(current,Runtime(),Runtime(),CurrentUpgradeBrokerObjects(),1200);
    }
    const bool started=uninstall?StartMachine():Spawn(Self(),L"--worker-prepare-data \""+target.wstring()+L"\"",Stage::prepare_data);
    if(!started)Fail(GetLastError());
  }
  std::wstring FailureText()const{
    if(result==ERROR_ELEVATION_REQUIRED){
      const auto environment=CollectInstallerEnvironment();
      if(environment.uac_setting==InstallerUac::disabled)return L"检测到 UAC 已关闭，无法取得普通用户环境。请恢复 Windows 用户账户控制后重试。";
      return L"未能取得普通用户环境。请查看诊断，并检查账户及“始终以管理员身份运行”设置。";
    }
    if(result==ERROR_CANT_ACCESS_FILE)return L"无法使用 Windows 本地用户数据目录。言舟需要普通本地目录，暂不支持链接或重定向。";
    if(result==ERROR_ACCESS_DENIED||result==DWORD(E_ACCESSDENIED))return L"Windows 拒绝了访问，请检查当前账户与所选位置的权限。";
    if(result==ERROR_CANCELLED)return uninstall?L"已取消管理员授权，未执行卸载。":L"已取消管理员授权。词库准备内容将安全回退。";
    if(result==10)return L"目录已有文件，或不是有效的本地词库位置。";
    if(result==11)return L"已有安装未通过同包完整性确认，原文件已保留。请查看诊断。";
    if(result==kPackageMismatch)return diagnostic_phase==InstallerPhase::machine_install
        ? L"系统组件与本安装包不匹配，原文件已保留。请查看诊断。" : L"词库目录已有其他文件，请选择空文件夹。";
    if(result==kSetupTempUnavailable)return L"无法写入用户临时目录。请检查目录权限和可用空间。";
    if(result==20||result==21)return L"文件处理失败，请检查所选目录的磁盘空间和权限。";
    if(result==23)return L"组件或系统依赖无法加载，请查看诊断。";
    if(result==24||result==25||result==26||result==29||result==32)return L"词库检查未通过，请查看诊断中的完整错误类别。";
    if(result==27)return L"无法访问词库目录，请检查位置和权限。";
    if(result==28)return L"路径包含链接或重解析点，请选择普通本地目录。";
    if(result==30)return uninstall?L"Windows 未完成输入法注销，程序文件已保留。":L"系统注册失败，请查看诊断和回退结果。";
    if(result==31)return L"安装失败，安全回退未完成。程序和词库已保留，请查看诊断。";
    if(result==ERROR_BUSY)return L"已有安装或卸载任务正在运行，请稍后再试。";
    if(result==kDowngradeRefused)return L"已安装更新的言舟版本，不能用旧版本覆盖。如需改用此版本，请先卸载当前版本。";
    if(result==ERROR_SHARING_VIOLATION)return L"上次卸载留下的文件仍被占用。请重启电脑后再安装。";
    wchar_t code[11]{};swprintf(code,11,L"0x%08lX",static_cast<unsigned long>(result));
    return std::wstring(L"操作未完成，错误码 ")+code+L"。请查看诊断。";
  }
  void Fail(DWORD code){
    result=code;status=FailureText();
    if(!uninstall&&old_broker_stopped&&!previous_install.empty()){StartBroker(previous_install);old_broker_stopped=false;}
    // An incomplete machine rollback can still reference this data directory.
    if(data_prepared&&code!=31&&!uninstall){
      if(Spawn(Self(),L"--worker-cleanup-data \""+target.wstring()+L"\"",Stage::cleanup_data))return;
      status+=L" 词库清理未完成，原文件已保留。";
    }
    page=3;stage=Stage::none;transaction.Release();Refresh();
  }
  bool UserStep(const wchar_t* executable,const std::wstring& args,Stage next){
    if(FAILED(ValidateMachineRuntime(Runtime()))){SetLastError(ERROR_ACCESS_DENIED);return false;}
    return Spawn(Runtime()/executable,args,next);
  }
  void Finish(){
    page=2;stage=Stage::none;shown=1.f;
    const bool runtime_trusted=uninstall||SUCCEEDED(ValidateMachineRuntime(Runtime()));
    if(!runtime_trusted)ConfigurationFailed(ERROR_ACCESS_DENIED,InstallerPhase::user_configuration);
    if(!uninstall&&runtime_trusted&&!broker_checked){
      broker_checked=true;status=L"正在确认新版引擎已启动…";
      if(UserStep(L"YANVY-Setup.exe",L"--activate-current-broker",Stage::verify_broker))return;
      ConfigurationFailed(GetLastError(),InstallerPhase::broker_readiness);
    }
    if(!cleanup_done&&runtime_trusted&&MayCleanupPreviousInstallation(uninstall,configuration_failed,broker_checked)){
      cleanup_done=true;
      const auto clean=[&](const std::filesystem::path& path,bool data_only){
        if(path.empty()||SameMachinePath(path,Runtime())||(!uninstall&&SameMachinePath(path,target)))return;
        const DWORD code=CleanupUserInstallation(path,data_only);if(code&&!cleanup_result)cleanup_result=code;
      };
      if(uninstall){
        clean(uninstall_data,true);
        if(remove_learning){
          LocalLearning storage(learning_root);
          const auto ini=learning_root/L"settings.ini";
          const bool paused=LocalLearning::UpdateSettings(learning_root,[&]{
            return WritePrivateProfileStringW(L"learning",L"enabled",L"0",ini.c_str())!=FALSE;
          });
          if((!paused||!storage.Clear())&&!cleanup_result)cleanup_result=ERROR_ACCESS_DENIED;
          if(!cleanup_result){RemoveDirectoryW(storage.Directory().c_str());learning_snapshot=false;}
        }
      }
      else{
        if(!MachineRuntimeShape(previous_install)&&FAILED(ValidatePreviousCleanup(previous_install)))clean(previous_install,false);
        if(!SameMachinePath(previous_data,previous_install))clean(previous_data,true);
      }
      // Per-release engine caches of superseded releases (all of them, also on
      // uninstall the current one). Best effort: a cache file still held by a
      // running engine is retried by the next setup run and never blocks it.
      const auto user_root=UserDataRoot();
      if(!user_root.empty())CleanupUserProfileCaches(user_root,kVersion,uninstall);
      if(cleanup_result){
        if(uninstall)ConfigurationFailed(cleanup_result,InstallerPhase::cleanup);
        else if(!configuration_failed)diagnostic_phase=InstallerPhase::cleanup;
      }
    }
    status=machine_result==3010?(uninstall?L"已卸载。已移出的占用文件将在下次重启时清理。":L"被占用的旧文件将在下次重启时清理。") :machine_result==33?(uninstall?L"已注销输入法。部分程序文件仍在使用，请查看诊断。":L"新版已安装。部分旧文件需检查，可查看诊断。"):L"任务已完成。";
    if(configuration_failed)status=uninstall?L"程序已卸载，部分用户文件或启动项未能清理。请查看诊断。":L"程序已安装，但当前用户配置未完成。请查看诊断；可打开设置检查方案。";
    else if(cleanup_result){status=L"新版已安装，部分旧文件正在使用或不可写，已保留。可查看诊断。";result=cleanup_result;}
    else result=machine_result;
    transaction.Release();Refresh();
  }
  void Complete(DWORD code){
    const auto finished=stage;stage=Stage::none;
    if(finished==Stage::cleanup_data){if(code==0)data_prepared=false;else status+=L" 词库清理未完成，文件已保留。";page=3;transaction.Release();Refresh();return;}
    if(finished==Stage::prepare_data){if(!PreparedDataAccepted(code)){Fail(code);return;}data_prepared=PreparedDataOwnedByAttempt(code);if(!StartMachine())Fail(GetLastError());return;}
    if(finished==Stage::machine){
      machine_result=code;
      if(code!=0&&code!=3010&&code!=33){Fail(code);return;}
      if(uninstall){
        // Remove only this user's startup entry for the build being removed
        // (or one whose server file is already gone), never a newer build's.
        const LSTATUS cleanup=RemoveOwnedRunEntries(HKEY_CURRENT_USER,Runtime());
        if(cleanup!=ERROR_SUCCESS&&cleanup!=ERROR_FILE_NOT_FOUND&&cleanup!=ERROR_PATH_NOT_FOUND)ConfigurationFailed(DWORD(cleanup),InstallerPhase::cleanup);
        Finish();return;
      }
      status=L"正在为当前用户启用言舟…";
      if(UserStep(L"YANVY-Setup.exe",L"--enable-user",Stage::enable_user))return;
      ConfigurationFailed(GetLastError(),InstallerPhase::user_profile);Finish();return;
    }
    if(code!=0)ConfigurationFailed(code,UserPhase(finished));
    if(finished==Stage::enable_user){
      status=L"正在切换到新版引擎…";std::wstring stop=L"--stop-previous-brokers";
      if(upgrade_broker.pid&&!old_broker_stopped)stop+=L" "+std::to_wstring(upgrade_broker.pid)+L" "+std::to_wstring(upgrade_broker.created)+L" \""+previous_install.wstring()+L"\"";
      if(UserStep(L"YANVY-Setup.exe",stop,Stage::stop_legacy))return;
      ConfigurationFailed(GetLastError(),InstallerPhase::cleanup);
    }
    if(finished==Stage::enable_user||finished==Stage::stop_legacy){status=L"正在保存所选输入方案…";if(UserStep(L"YANVY-Settings.exe",L"--apply-schema "+std::to_wstring(schema),Stage::apply_schema))return;ConfigurationFailed(GetLastError(),InstallerPhase::user_scheme);}
    Finish();
  }
};
// Diagnostics / notes window: same custom-drawn surface as the main window.
// The diagnostic view shows a readable Chinese summary followed by the raw,
// copyable key=value report; nothing is uploaded.
// Not 1 or 2: IsDialogMessage sends IDOK/IDCANCEL for Enter/Esc.
constexpr int notes_text_id=201,notes_copy_id=202,notes_close_id=203;
struct NotesState {
  View* view=nullptr;bool diagnostics=false;std::wstring raw;HFONT title{};HBRUSH card{};
  ~NotesState(){if(title)DeleteObject(title);if(card)DeleteObject(card);}
};
std::wstring WithCrLf(const std::wstring& raw){
  std::wstring text;text.reserve(raw.size()+raw.size()/16);
  for(size_t index=0;index<raw.size();++index){if(raw[index]==L'\n'&&(index==0||raw[index-1]!=L'\r'))text+=L'\r';text+=raw[index];}
  return text;
}
bool CopyText(HWND owner,const std::wstring& text){
  if(!OpenClipboard(owner))return false;
  bool ok=false;EmptyClipboard();
  if(HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t))){
    if(auto target=static_cast<wchar_t*>(GlobalLock(memory))){memcpy(target,text.c_str(),(text.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);ok=SetClipboardData(CF_UNICODETEXT,memory)!=nullptr;}
    if(!ok)GlobalFree(memory);
  }
  CloseClipboard();return ok;
}
LRESULT CALLBACK NotesProc(HWND window,UINT message,WPARAM wp,LPARAM lp){
  auto state=reinterpret_cast<NotesState*>(GetWindowLongPtrW(window,GWLP_USERDATA));
  if(message==WM_CREATE){
    auto view=static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    state=new NotesState;state->view=view;state->diagnostics=view->show_diagnostics;
    state->title=Font(view->D(20),FW_SEMIBOLD);state->card=CreateSolidBrush(RGB(255,255,255));
    SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
    std::wstring text;
    if(state->diagnostics){
      auto phase=view->configuration_failed?view->configuration_phase:view->diagnostic_phase;
      if(view->result==26||(view->result&0xffff0000u)==0xa1260000u)phase=InstallerPhase::engine_check;
      const auto environment=CollectInstallerEnvironment();
      state->raw=FormatInstallerDiagnostic(phase,view->result,environment);
      text=WithCrLf(FormatInstallerDiagnosticReadable(phase,view->result,environment));
    }else if(auto data=FindResourceW(view->instance,MAKEINTRESOURCEW(102),RT_RCDATA)){
      auto bytes=static_cast<const char*>(LockResource(LoadResource(view->instance,data)));auto raw=Wide(std::string(bytes,SizeofResource(view->instance,data)));if(!raw.empty()&&raw.front()==0xfeff)raw.erase(0,1);
      text=WithCrLf(raw);
    }
    const auto child=[&](const wchar_t* cls,const wchar_t* label,DWORD style,int id){return CreateWindowExW(0,cls,label,WS_CHILD|WS_VISIBLE|style,0,0,1,1,window,reinterpret_cast<HMENU>(INT_PTR(id)),view->instance,nullptr);};
    auto edit=child(L"EDIT",text.c_str(),WS_VSCROLL|WS_TABSTOP|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|ES_NOHIDESEL,notes_text_id);
    SendMessageW(edit,WM_SETFONT,reinterpret_cast<WPARAM>(view->body),TRUE);SendMessageW(edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(view->D(6),view->D(6)));
    // One tab stop aligns the value column of the readable summary.
    UINT tab=64;SendMessageW(edit,EM_SETTABSTOPS,1,reinterpret_cast<LPARAM>(&tab));
    if(state->diagnostics)child(L"BUTTON",L"复制原始信息",BS_OWNERDRAW|WS_TABSTOP,notes_copy_id);
    auto close=child(L"BUTTON",L"关闭",BS_OWNERDRAW|WS_TABSTOP,notes_close_id);
    for(int id:{notes_copy_id,notes_close_id})if(auto button=GetDlgItem(window,id)){SendMessageW(button,WM_SETFONT,reinterpret_cast<WPARAM>(view->strong),TRUE);TrackSurface(button);}
    SetFocus(close);return 0;}
  if(!state)return DefWindowProcW(window,message,wp,lp);
  View& v=*state->view;
  if(message==WM_SIZE){
    const int w=LOWORD(lp),h=HIWORD(lp);
    MoveWindow(GetDlgItem(window,notes_text_id),v.D(36),v.D(100),w-v.D(72),h-v.D(100)-v.D(92),TRUE);
    MoveWindow(GetDlgItem(window,notes_close_id),w-v.D(24)-v.D(96),h-v.D(62),v.D(96),v.D(38),TRUE);
    if(auto copy=GetDlgItem(window,notes_copy_id))MoveWindow(copy,w-v.D(24)-v.D(96)-v.D(12)-v.D(132),h-v.D(62),v.D(132),v.D(38),TRUE);
    InvalidateRect(window,nullptr,FALSE);return 0;}
  if(message==WM_ERASEBKGND)return 1;
  if(message==WM_PAINT){
    PAINTSTRUCT ps{};HDC dc=BeginPaint(window,&ps);RECT rect{};GetClientRect(window,&rect);
    auto buffer=CreateCompatibleDC(dc);auto bitmap=CreateCompatibleBitmap(dc,rect.right,rect.bottom);auto old=SelectObject(buffer,bitmap);
    const auto p=Palette::Get(false);
    Fill(buffer,rect,Canvas());
    Fill(buffer,{0,0,rect.right,v.D(4)},p.accent);
    Label(buffer,state->diagnostics?L"本机诊断":L"版本与开源说明",{v.D(24),v.D(24),rect.right-v.D(24),v.D(56)},state->title,p.text);
    Label(buffer,state->diagnostics?L"仅在本机显示，不会上传。反馈问题时可复制原始信息。":L"言舟免费开源，无广告，不上传输入内容。",{v.D(24),v.D(58),rect.right-v.D(24),v.D(82)},v.caption_font,p.muted);
    Rounded(buffer,{v.D(24),v.D(92),rect.right-v.D(24),rect.bottom-v.D(84)},v.D(12),p.background,p.border);
    Fill(buffer,{0,rect.bottom-v.D(76),rect.right,rect.bottom-v.D(75)},p.line);
    BitBlt(dc,0,0,rect.right,rect.bottom,buffer,0,0,SRCCOPY);SelectObject(buffer,old);DeleteObject(bitmap);DeleteDC(buffer);EndPaint(window,&ps);return 0;}
  if(message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT){auto dc=reinterpret_cast<HDC>(wp);SetBkColor(dc,RGB(255,255,255));SetTextColor(dc,RGB(22,44,62));return reinterpret_cast<LRESULT>(state->card);}
  if(message==WM_DRAWITEM){
    auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);wchar_t text[40]{};GetWindowTextW(item.hwndItem,text,40);
    Fill(item.hDC,item.rcItem,Canvas());
    v.Button(item.hDC,item.rcItem,text,item.CtlID==notes_close_id,(item.itemState&ODS_DISABLED)!=0,(item.itemState&ODS_FOCUS)!=0,(item.itemState&ODS_SELECTED)!=0,SurfaceHot(item.hwndItem));
    return TRUE;}
  if(message==WM_COMMAND){
    if(LOWORD(wp)==notes_copy_id){
      if(CopyText(window,state->raw)){SetWindowTextW(GetDlgItem(window,notes_copy_id),L"已复制");SetTimer(window,1,1600,nullptr);}
      return 0;}
    if(LOWORD(wp)==notes_close_id||LOWORD(wp)==IDCANCEL){DestroyWindow(window);return 0;}
  }
  if(message==WM_TIMER&&wp==1){KillTimer(window,1);SetWindowTextW(GetDlgItem(window,notes_copy_id),L"复制原始信息");return 0;}
  if(message==WM_CLOSE){DestroyWindow(window);return 0;}
  if(message==WM_NCDESTROY){SetWindowLongPtrW(window,GWLP_USERDATA,0);delete state;return 0;}
  return DefWindowProcW(window,message,wp,lp);
}
LRESULT CALLBACK Proc(HWND window,UINT message,WPARAM wp,LPARAM lp){
  auto v=reinterpret_cast<View*>(GetWindowLongPtrW(window,GWLP_USERDATA));
  if(message==WM_NCCREATE){v=static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);v->window=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(v));}
  if(!v)return DefWindowProcW(window,message,wp,lp);
  if(message==WM_CREATE){v->dpi=FitSurfaceDpi(window,GetDpiForWindow(window),800,560);v->Fonts();
    auto control=[&](const wchar_t* cls,const wchar_t* text,DWORD style,int id){return CreateWindowExW(0,cls,text,WS_CHILD|WS_VISIBLE|style,0,0,1,1,window,reinterpret_cast<HMENU>(INT_PTR(id)),v->instance,nullptr);};
    v->heading=control(L"STATIC",L"",SS_LEFT|SS_CENTERIMAGE,110);v->path_control=control(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP|(v->uninstall?ES_READONLY:0),111);
    v->status_control=control(L"STATIC",L"",SS_LEFT,112);v->primary=control(L"BUTTON",L"",BS_OWNERDRAW|WS_TABSTOP,primary_id);
    v->schema_box=control(L"COMBOBOX",L"默认输入方案",CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_TABSTOP,114);for(auto text:ime::kSchemaLabels)SendMessageW(v->schema_box,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
    v->learning_choice=control(L"BUTTON",L"同时删除本地学习词句",BS_AUTOCHECKBOX|WS_TABSTOP,remove_learning_id);
    v->secondary=control(L"BUTTON",L"取消",BS_OWNERDRAW|WS_TABSTOP,secondary_id);v->browse=control(L"BUTTON",L"更改",BS_OWNERDRAW|WS_TABSTOP,browse_id);
    v->notes=control(L"BUTTON",L"版本与开源说明",BS_OWNERDRAW|WS_TABSTOP,notes_id);v->settings=control(L"BUTTON",L"打开设置",BS_OWNERDRAW|WS_TABSTOP,settings_id);
    // A start-up refusal already carries its own explanation.
    if(v->page==0)v->status=v->preview?L"界面预览 · 不执行安装或更改系统注册":v->uninstall?L"卸载将请求 Windows 管理员授权。":L"安装包未签名。安装系统组件时，将请求管理员授权。";
    v->Layout();return 0;
  }
  if(message==WM_ERASEBKGND)return 1;
  if(message==WM_PAINT){PAINTSTRUCT ps{};HDC dc=BeginPaint(window,&ps);RECT rect{};GetClientRect(window,&rect);auto buffer=CreateCompatibleDC(dc);auto bitmap=CreateCompatibleBitmap(dc,rect.right,rect.bottom);auto old=SelectObject(buffer,bitmap);v->Draw(buffer,true);BitBlt(dc,0,0,rect.right,rect.bottom,buffer,0,0,SRCCOPY);SelectObject(buffer,old);DeleteObject(bitmap);DeleteDC(buffer);EndPaint(window,&ps);return 0;}
  if(message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT||message==WM_CTLCOLORLISTBOX){auto dc=reinterpret_cast<HDC>(wp);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,reinterpret_cast<HWND>(lp)==v->status_control?(v->page==3?RGB(165,58,44):RGB(94,116,133)):RGB(22,44,62));return reinterpret_cast<LRESULT>(reinterpret_cast<HWND>(lp)==v->path_control?v->card:v->white);}
  if(message==WM_MEASUREITEM){reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=v->D(30);return TRUE;}
  if(message==WM_DRAWITEM){auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);wchar_t text[80]{};
    if(item.CtlID==114){if(item.itemID==UINT(-1))return TRUE;auto p=Palette::Get(false);Fill(item.hDC,item.rcItem,(item.itemState&ODS_SELECTED)?p.selection:p.background);SendMessageW(item.hwndItem,CB_GETLBTEXT,item.itemID,reinterpret_cast<LPARAM>(text));auto r=item.rcItem;r.left+=v->D(10);Label(item.hDC,text,r,v->body,p.text);return TRUE;}
    GetWindowTextW(item.hwndItem,text,80);
    if(item.CtlID==notes_id){Fill(item.hDC,item.rcItem,Canvas());Label(item.hDC,text,item.rcItem,v->caption_font,RGB(12,109,108));if(item.itemState&ODS_FOCUS){RECT r=item.rcItem;InflateRect(&r,-v->D(3),-v->D(3));DrawFocusRect(item.hDC,&r);}}
    else {Fill(item.hDC,item.rcItem,item.CtlID==browse_id?RGB(255,255,255):Canvas());v->Button(item.hDC,item.rcItem,text,item.CtlID==primary_id,(item.itemState&ODS_DISABLED)!=0,(item.itemState&ODS_FOCUS)!=0,(item.itemState&ODS_SELECTED)!=0,SurfaceHot(item.hwndItem));}
    return TRUE;}
  if(message==WM_DPICHANGED){v->dpi=FitSurfaceDpi(window,HIWORD(wp),800,560);auto r=reinterpret_cast<RECT*>(lp);RECT size{0,0,v->D(800),v->D(560)};AdjustWindowRectExForDpi(&size,GetWindowLongW(window,GWL_STYLE),FALSE,0,HIWORD(wp));SetWindowPos(window,nullptr,r->left,r->top,size.right-size.left,size.bottom-size.top,SWP_NOZORDER|SWP_NOACTIVATE);v->Fonts();v->Layout();return 0;}
  if(message==WM_TIMER){
    if(wp==2){v->Animate();return 0;}
    if(wp==3){v->PreviewStep();return 0;}
    if(v->worker&&WaitForSingleObject(v->worker,0)==WAIT_OBJECT_0){
      KillTimer(window,1);DWORD code=ERROR_GEN_FAILURE;GetExitCodeProcess(v->worker,&code);CloseHandle(v->worker);v->worker=nullptr;v->Complete(code);}
    return 0;}
  if(message==WM_COMMAND){if(LOWORD(wp)==111&&HIWORD(wp)==EN_CHANGE){if(v->path_control){wchar_t path[32768]{};GetWindowTextW(v->path_control,path,32768);v->target=std::filesystem::path(path);}return 0;}if(LOWORD(wp)==114&&HIWORD(wp)==CBN_SELCHANGE){v->schema=uint32_t(SendMessageW(v->schema_box,CB_GETCURSEL,0,0));return 0;}switch(LOWORD(wp)){
    case primary_id:if(v->page==2||v->Refused())DestroyWindow(window);else if(v->page!=1)v->Start();return 0;
    case secondary_id:if(v->page!=1)DestroyWindow(window);return 0;
    // Esc (delivered as IDCANCEL by IsDialogMessage) closes the window except
    // while a transaction runs; the close button is disabled then as well.
    case IDCANCEL:if(v->page!=1)DestroyWindow(window);return 0;
    case browse_id:v->Browse();return 0;
    case settings_id:{const auto runtime=v->Runtime();if(FAILED(ValidateMachineRuntime(runtime))){v->configuration_failed=true;v->result=ERROR_ACCESS_DENIED;v->status=L"系统组件验证未通过，请查看诊断。";v->Refresh();return 0;}auto exe=runtime/L"YANVY-Settings.exe";ShellExecuteW(window,L"open",exe.c_str(),nullptr,runtime.c_str(),SW_SHOWNORMAL);return 0;}
    case notes_id:{WNDCLASSW wc{};wc.hInstance=v->instance;wc.lpfnWndProc=NotesProc;wc.lpszClassName=L"YANVY.Setup.Notes";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(v->instance,MAKEINTRESOURCEW(1));RegisterClassW(&wc);
      v->show_diagnostics=v->NeedsDiagnostic();
      RECT frame{0,0,v->D(640),v->D(520)};const DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_MINIMIZEBOX|WS_MAXIMIZEBOX;
      AdjustWindowRectExForDpi(&frame,style,FALSE,WS_EX_CONTROLPARENT,v->dpi);
      RECT owner{};GetWindowRect(window,&owner);
      const int width=frame.right-frame.left,height=frame.bottom-frame.top;
      auto notes=CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,v->show_diagnostics?L"言舟 · 本机诊断":L"言舟 · 版本与开源说明",style,
          owner.left+((owner.right-owner.left)-width)/2,owner.top+((owner.bottom-owner.top)-height)/2,width,height,window,nullptr,v->instance,v);
      ShowWindow(notes,SW_SHOWNORMAL);return 0;}
  }}
  if(message==WM_CLOSE){if(v->page!=1)DestroyWindow(window);return 0;}
  if(message==WM_DESTROY){PostQuitMessage(0);return 0;}
  return DefWindowProcW(window,message,wp,lp);
}
}
int InstallerUI(HINSTANCE instance,bool uninstall,bool preview,int show,DWORD startup_error){
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);
  View view;view.instance=instance;view.uninstall=uninstall;view.preview=preview;
  if(uninstall){
    view.target=ModuleDir();
    if(!preview){view.learning_root=UserDataRoot();view.uninstall_data=InstalledDataRoot(view.target);view.InspectLearning();}
  }
  else{
    if(ReadPreviousInstallation(view.previous_install,view.previous_data)==ERROR_SUCCESS&&!view.previous_install.empty()){
      view.schema=ReadSchemaPreference(PreferenceRoot(view.previous_install));
      PackageManifest manifest;const bool reusable=SameMachinePath(view.previous_install,view.Runtime())&&SUCCEEDED(ValidateMachineRuntime(view.previous_install))&&ValidInstallPath(view.previous_data)&&LoadPackageManifest(instance,manifest)&&InspectPackageDestination(view.previous_data,manifest,true)==PackageDestination::reusable;
      view.target=SelectExistingInstallData(view.target,view.previous_install,view.Runtime(),view.previous_data,reusable);}}
  if(!startup_error&&!preview&&UserDataRoot().empty())startup_error=ERROR_CANT_ACCESS_FILE;
  if(preview&&startup_error==kDowngradeRefused){
    // Interface check of the downgrade refusal exactly as Start() shows it.
    view.page=3;view.result=kDowngradeRefused;view.diagnostic_phase=InstallerPhase::startup;
    view.status=std::wstring(L"已安装更新的言舟 9.9.9，不能用旧版本 ")+kVersion+L" 覆盖。如需改用此版本，请先卸载当前版本。";
  }
  else if(startup_error){view.startup_blocked=true;view.page=3;view.result=startup_error;view.diagnostic_phase=InstallerPhase::startup;view.status=view.FailureText();}
  WNDCLASSW wc{};wc.hInstance=instance;wc.lpfnWndProc=Proc;wc.lpszClassName=L"YANVY.Setup.rc1";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));RegisterClassW(&wc);
  UINT dpi=FitSurfaceDpi(nullptr,GetDpiForSystem(),800,560);RECT rect{0,0,MulDiv(800,int(dpi),96),MulDiv(560,int(dpi),96)};DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;AdjustWindowRectExForDpi(&rect,style,FALSE,0,dpi);
  HWND window=CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,uninstall?L"言舟 · 卸载":L"言舟 · 安装",style,CW_USEDEFAULT,CW_USEDEFAULT,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,instance,&view);
  if(!window)return 1;
  CenterSurface(window);ShowWindow(window,show);MSG message;
  while(GetMessageW(&message,nullptr,0,0)>0){
    // Route keyboard navigation (Tab, Esc) to whichever top-level installer
    // window owns the message: the main window or the diagnostics window.
    HWND root=message.hwnd?GetAncestor(message.hwnd,GA_ROOT):nullptr;
    if(root&&IsDialogMessageW(root,&message))continue;
    TranslateMessage(&message);DispatchMessageW(&message);
  }
  return 0;
}
int RenderInstaller(HINSTANCE instance,const std::filesystem::path& output,UINT dpi,int page){
  if(dpi<96||dpi>288||page<0||page>4||std::filesystem::exists(output))return 2;
  View v;v.instance=instance;v.dpi=dpi;v.page=page==4?0:page;v.uninstall=page==4;v.Fonts();v.result=page==3?kPackageMismatch:0;v.status=page==3?v.FailureText():page==2?L"任务已完成。":page==1?L"正在处理，请稍候…":page==4?L"卸载将请求 Windows 管理员授权。":L"安装包未签名。安装系统组件时，将请求管理员授权。";
  HDC screen=GetDC(nullptr),dc=CreateCompatibleDC(screen);HBITMAP bitmap=CreateCompatibleBitmap(screen,v.D(800),v.D(560));auto old=SelectObject(dc,bitmap);v.Draw(dc,false);SelectObject(dc,old);DeleteDC(dc);ReleaseDC(nullptr,screen);
  int result=1;{Gdiplus::Bitmap png(bitmap,nullptr);CLSID encoder{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};if(png.Save(output.c_str(),&encoder,nullptr)==Gdiplus::Ok)result=0;}DeleteObject(bitmap);return result;
}
}
