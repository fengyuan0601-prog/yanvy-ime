// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "input_schemas.hpp"
#include <sddl.h>
#include <aclapi.h>
#include <shlobj.h>
#include <string>
#include <filesystem>
#include <vector>
#include "protocol.hpp"

namespace yanvy {
#ifdef YANVY_TSF_HOST_FIXTURE
// Set explicitly before process-local activation by the manual RichEdit host.
// This state and its initializer are absent from every distributable binary.
inline std::filesystem::path fixture_user_root;
#endif
inline std::wstring Wide(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
  if (!n) return {};
  std::wstring v(n, 0);
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), v.data(), n);
  return v;
}
inline std::string Utf8(const std::wstring& s) {
  if (s.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
  if (!n) return {};
  std::string v(n, 0);
  WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), v.data(), n, nullptr, nullptr);
  return v;
}
inline std::filesystem::path ModuleDir(HMODULE module = nullptr) {
  std::wstring path(32768, 0);
  DWORD n = GetModuleFileNameW(module, path.data(), DWORD(path.size()));
  path.resize(n);
  return std::filesystem::path(path).parent_path();
}
// User settings are shared across upgrades; the installed file supplies the
// initial choice and migrated defaults until the user saves a preference.
inline std::wstring UserSid();
inline bool PlainLocalPath(std::filesystem::path path) {
  if(!path.is_absolute()||path.root_name().wstring().size()!=2)return false;
  UINT drive=GetDriveTypeW(path.root_path().c_str());
  if(drive!=DRIVE_FIXED&&drive!=DRIVE_REMOVABLE)return false;
  for(;!path.empty();path=path.parent_path()){
    DWORD attributes=GetFileAttributesW(path.c_str());
    if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
    if(path==path.parent_path())break;
  }
  return true;
}
inline bool CanCreateUserData(std::filesystem::path path) {
  while(!path.empty()&&GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES){
    auto parent=path.parent_path();if(parent==path)return false;path=parent;
  }
  if(path.empty())return false;
  // Settings are files at the user root; allowing only subdirectory creation
  // is insufficient and selects a location where saving preferences fails.
  HANDLE directory=CreateFileW(path.c_str(),FILE_ADD_FILE|FILE_ADD_SUBDIRECTORY,
      FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
  if(directory==INVALID_HANDLE_VALUE)return false;
  CloseHandle(directory);return true;
}
// Off by default. When on, text fields that declare no input type learn like
// declared prose fields. Password and other sensitive scopes are never affected.
inline bool LearningInOrdinaryFields(const std::filesystem::path& root) {
  return GetPrivateProfileIntW(L"learning",L"ordinary_fields",0,(root/L"settings.ini").c_str())==1;
}
// Off by default: tapping Shift alone also switches Chinese / English.
inline bool ShiftTogglesMode(const std::filesystem::path& root) {
  return GetPrivateProfileIntW(L"input",L"shift_toggle",0,(root/L"settings.ini").c_str())==1;
}
inline std::filesystem::path InstalledDataRoot(const std::filesystem::path& runtime) {
  wchar_t value[32768]{};
  GetPrivateProfileStringW(L"paths",L"data_root",L"",value,DWORD(std::size(value)),(runtime/L"installation.ini").c_str());
  if(!value[0])return runtime;
  const auto selected=std::filesystem::path(value);
  if(!PlainLocalPath(selected))return {};
  std::error_code error;
  // The protected bundle remains available to another Windows account that
  // cannot read the installing user's chosen data directory.
  return std::filesystem::is_directory(selected/L"data",error)&&!error?selected:runtime;
}
// A profile moved with a junction (for example C:\Users -> D:\Users) is used
// through its resolved local target. The target itself must be a plain local
// path; network shares and further links are still refused.
inline std::filesystem::path ResolveLocalPath(const std::filesystem::path& path) {
  if(PlainLocalPath(path))return path;
  if(!path.is_absolute())return {};
  auto existing=path;
  while(!existing.empty()&&GetFileAttributesW(existing.c_str())==INVALID_FILE_ATTRIBUTES){
    const auto parent=existing.parent_path();if(parent==existing)return {};existing=parent;
  }
  HANDLE handle=CreateFileW(existing.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,
      OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
  if(handle==INVALID_HANDLE_VALUE)return {};
  std::wstring final(32768,L'\0');
  const DWORD length=GetFinalPathNameByHandleW(handle,final.data(),DWORD(final.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
  CloseHandle(handle);
  if(!length||length>=final.size())return {};
  final.resize(length);
  if(final.compare(0,4,L"\\\\?\\")==0)final.erase(0,4);
  if(final.compare(0,4,L"UNC\\")==0)return {};
  std::error_code error;
  const auto rest=path.lexically_relative(existing);
  auto resolved=rest.empty()||rest==L"."?std::filesystem::path(final):std::filesystem::path(final)/rest;
  return PlainLocalPath(resolved)?resolved:std::filesystem::path{};
}
// The engine never loads a chosen location that became unsafe (a link, a
// network or removed drive); the protected copy beside the program keeps
// input working. Installer and cleanup code keep using InstalledDataRoot.
inline std::filesystem::path EngineDataRoot(const std::filesystem::path& runtime) {
  auto selected=InstalledDataRoot(runtime);
  std::error_code error;
  if(selected.empty()&&std::filesystem::is_directory(runtime/L"data",error)&&!error)return runtime;
  return selected;
}
inline std::filesystem::path UserDataRoot() {
#ifdef YANVY_TSF_HOST_FIXTURE
  return fixture_user_root;
#else
  static const auto root=[]{
    PWSTR local=nullptr;
    // A newly loaded Windows profile may not have created LocalAppData yet.
    // Writers validate the local path before explicitly creating directories.
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_DONT_VERIFY,nullptr,&local))) return std::filesystem::path{};
    auto path=std::filesystem::path(local)/L"YANVY";
    CoTaskMemFree(local);return ResolveLocalPath(path);
  }();
  return root;
#endif
}
inline bool OwnedByAccount(const std::filesystem::path& path,const std::wstring& sid) {
  HANDLE object=CreateFileW(path.c_str(),READ_CONTROL,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
      nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  if(object==INVALID_HANDLE_VALUE)return false;
  PSID owner=nullptr,expected=nullptr;
  PSECURITY_DESCRIPTOR descriptor=nullptr;
  const DWORD status=GetSecurityInfo(object,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION,&owner,nullptr,nullptr,nullptr,&descriptor);
  CloseHandle(object);
  const bool match=status==ERROR_SUCCESS&&owner&&ConvertStringSidToSidW(sid.c_str(),&expected)&&EqualSid(owner,expected);
  if(expected)LocalFree(expected);
  if(descriptor)LocalFree(descriptor);
  return match;
}
// Called by the broker or a settings writer, never by the TSF key handler.
inline void MigrateLegacyUserData(const std::filesystem::path& root){
  if(root.empty()||!PlainLocalPath(root)||GetDriveTypeW(L"E:\\")!=DRIVE_FIXED)return;
  const auto sid=UserSid();
  if(sid.empty())return;
  const auto legacy=std::filesystem::path(L"E:\\Codex\\Programs\\YANVY-UserData")/sid;
  if(!PlainLocalPath(legacy)||!OwnedByAccount(legacy,sid))return;
  std::error_code error;
  if(!std::filesystem::is_directory(legacy,error)||error)return;
  std::filesystem::create_directories(root,error);
  if(error)return;
  // Serialize legacy import and make successful import one-way. Existing
  // settings or a removed dictionary must not be restored on the next launch.
  const auto marker=root/L"legacy-e-migrated";
  if(GetFileAttributesW(marker.c_str())!=INVALID_FILE_ATTRIBUTES)return;
  const auto lock=root/L"legacy-e-migration.lock";
  HANDLE lease=CreateFileW(lock.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
      FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  if(lease==INVALID_HANDLE_VALUE)return;
  struct Lease{HANDLE handle;~Lease(){CloseHandle(handle);}} guard{lease};
  if(GetFileAttributesW(marker.c_str())!=INVALID_FILE_ATTRIBUTES)return;
  const auto transfer=[&](const std::filesystem::path& name,bool settings){
    const auto source=legacy/name,destination=root/name;
    if(!std::filesystem::is_regular_file(source,error)||error)return !error||error==std::errc::no_such_file_or_directory;
    if(!PlainLocalPath(source)||!OwnedByAccount(source,sid)||!PlainLocalPath(destination))return false;
    if(std::filesystem::exists(destination,error))return !error;
    std::filesystem::create_directories(destination.parent_path(),error);if(error)return false;
    const auto staging=destination.parent_path()/(destination.filename().wstring()+L".legacy-import");
    if(!PlainLocalPath(staging)||!CopyFileW(source.c_str(),staging.c_str(),FALSE))return false;
    // Consent previously stored outside the Windows user profile needs a new
    // opt-in. Encrypted phrases are still migrated under the same account.
    const bool ready=!settings||WritePrivateProfileStringW(L"learning",L"enabled",L"0",staging.c_str());
    const bool committed=ready&&MoveFileExW(staging.c_str(),destination.c_str(),MOVEFILE_WRITE_THROUGH);
    if(!committed)DeleteFileW(staging.c_str());
    return committed;
  };
  if(transfer(L"settings.ini",true)&&transfer(L"local-learning\\phrases-v1.dat",false)){
    const HANDLE done=CreateFileW(marker.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(done!=INVALID_HANDLE_VALUE)CloseHandle(done);
  }
}
inline std::filesystem::path PreferenceRoot(const std::filesystem::path& install) {
#ifdef YANVY_TSF_HOST_FIXTURE
  (void)install;return fixture_user_root;
#else
  auto user=UserDataRoot();
  std::error_code error;
  return !user.empty()&&std::filesystem::is_regular_file(user/L"settings.ini",error)?user:install;
#endif
}
inline uint32_t ReadSchemaPreference(const std::filesystem::path& root) {
  UINT value=GetPrivateProfileIntW(L"input",L"schema",1,(root/L"settings.ini").c_str());
  return value<ime::kSchemaCount?value:1;
}
inline uint32_t ReadPinyinSchemaPreference(const std::filesystem::path& root) {
  UINT value=GetPrivateProfileIntW(L"input",L"pinyin_schema",1,(root/L"settings.ini").c_str());
  return value>0&&value<ime::kSchemaCount?value:1;
}
inline uint32_t ReadDoubleSchemaPreference(const std::filesystem::path& root) {
  UINT value=GetPrivateProfileIntW(L"input",L"double_schema",2,(root/L"settings.ini").c_str());
  return value>=2&&value<ime::kSchemaCount?value:2;
}
inline std::wstring ReadInputRevision(const std::filesystem::path& root) {
  wchar_t value[64]{};GetPrivateProfileStringW(L"input",L"change_id",L"",value,64,(root/L"settings.ini").c_str());return value;
}
inline std::wstring UserSid() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
  DWORD length = 0;
  GetTokenInformation(token, TokenUser, nullptr, 0, &length);
  std::vector<BYTE> data(length);
  bool ok = GetTokenInformation(token, TokenUser, data.data(), length, &length);
  CloseHandle(token);
  if (!ok) return {};
  LPWSTR sid = nullptr;
  if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid, &sid)) return {};
  std::wstring result(sid);
  LocalFree(sid);
  return result;
}
// Fixture suffix is compiled out of distributable binaries; it isolates
// protocol tests from an installed broker in the user's desktop session.
#if defined(YANVY_BROKER_FIXTURE) || defined(YANVY_TSF_HOST_FIXTURE)
inline std::wstring test_object_suffix;
#endif
inline std::wstring ObjectNameForVersion(const wchar_t* prefix, unsigned version) {
  DWORD session = 0;
  ProcessIdToSessionId(GetCurrentProcessId(), &session);
  auto name = std::wstring(prefix) + L"YANVY-v" + std::to_wstring(version) + L"-" + UserSid() + L"-" + std::to_wstring(session);
#if defined(YANVY_BROKER_FIXTURE) || defined(YANVY_TSF_HOST_FIXTURE)
  if (!test_object_suffix.empty()) name += L"-test-" + test_object_suffix;
#endif
  return name;
}
inline std::wstring ObjectName(const wchar_t* prefix) { return ObjectNameForVersion(prefix,kBrokerVersion); }
inline std::wstring PipeName() { return ObjectName(L"\\\\.\\pipe\\"); }
// Bound both the connection and each IO operation. A failed engine never
// leaves a host application waiting indefinitely for a keyboard response.
inline bool Transfer(HANDLE pipe, void* buffer, DWORD size, bool write, DWORD timeout = 500) {
  OVERLAPPED ov{};
  ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!ov.hEvent) return false;
  DWORD done = 0;
  BOOL ok = write ? WriteFile(pipe, buffer, size, &done, &ov) : ReadFile(pipe, buffer, size, &done, &ov);
  if (!ok && GetLastError() == ERROR_IO_PENDING) {
    if (WaitForSingleObject(ov.hEvent, timeout) == WAIT_OBJECT_0)
      ok = GetOverlappedResult(pipe, &ov, &done, FALSE);
    else {
      CancelIoEx(pipe, &ov);
      GetOverlappedResult(pipe, &ov, &done, TRUE);
      ok = FALSE;
    }
  }
  CloseHandle(ov.hEvent);
  return ok && done == size;
}
inline HRESULT VerifyBrokerPipeServer(HANDLE pipe, bool for_settings=false);
inline bool Call(const Request& request, Response& response, int attempts=20, DWORD timeout=500) {
  HANDLE pipe = INVALID_HANDLE_VALUE;
  const auto pipe_name = PipeName();
  for (int attempt=0; attempt<attempts; ++attempt) {
    pipe = CreateFileW(pipe_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                      OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (pipe != INVALID_HANDLE_VALUE) break;
    if (GetLastError() != ERROR_PIPE_BUSY && GetLastError() != ERROR_FILE_NOT_FOUND) return false;
    if (attempt+1 < attempts) Sleep(5);
  }
  if (pipe == INVALID_HANDLE_VALUE) return false;
  struct PipeGuard { HANDLE handle; ~PipeGuard() { CloseHandle(handle); } } guard{pipe};
  // Authenticate the connected handle before writing any input or accepting text.
#if (defined(YANVY_BROKER_FIXTURE) || defined(YANVY_TSF_HOST_FIXTURE)) && !defined(YANVY_SETTINGS_LAUNCH_FIXTURE)
  const bool isolated_fixture = !test_object_suffix.empty();
#else
  constexpr bool isolated_fixture = false;
#endif
  if (!isolated_fixture && FAILED(VerifyBrokerPipeServer(pipe))) return false;
  DWORD mode = PIPE_READMODE_MESSAGE;
  bool ok = SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr) &&
      Transfer(pipe, const_cast<Request*>(&request), sizeof(request), true, timeout) &&
      Transfer(pipe, &response, sizeof(response), false, timeout);
  BYTE ack = 1;
  if (ok) Transfer(pipe, &ack, sizeof(ack), true, timeout);
  return ok && response.magic == kMagic && response.version == kProtocol && response.ok;
}
inline bool StartUserProcess(const std::filesystem::path& exe,std::wstring command,const std::filesystem::path& root,DWORD* launch_error=nullptr) {
  const auto fail=[&](DWORD error){error=error?error:ERROR_GEN_FAILURE;if(launch_error)*launch_error=error;SetLastError(error);return false;};
  if(launch_error)*launch_error=ERROR_SUCCESS;
  STARTUPINFOW si{sizeof(si)};
  PROCESS_INFORMATION pi{};
  HANDLE own=nullptr;TOKEN_ELEVATION elevation{};DWORD bytes=0;
  if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&own))return fail(GetLastError());
  const bool known=GetTokenInformation(own,TokenElevation,&elevation,sizeof(elevation),&bytes)!=FALSE;
  const DWORD token_error=GetLastError();CloseHandle(own);if(!known)return fail(token_error);
  BOOL launched=FALSE;
  DWORD error=ERROR_ACCESS_DENIED;
  if(!elevation.TokenIsElevated){
    launched=CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,root.c_str(),&si,&pi);
    if(!launched)error=GetLastError();
  }else{
    // An elevated host must not start a broker that writes to user data with
    // its administrator token. Use this same user's unelevated shell token.
    DWORD pid=0;GetWindowThreadProcessId(GetShellWindow(),&pid);
    HANDLE shell=pid?OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid):nullptr;
    HANDLE token=nullptr;
    if(shell&&OpenProcessToken(shell,TOKEN_QUERY|TOKEN_DUPLICATE|TOKEN_ASSIGN_PRIMARY,&token)){
      TOKEN_ELEVATION shell_elevation{};DWORD size=0;
      GetTokenInformation(token,TokenUser,nullptr,0,&size);std::vector<BYTE> user(size);
      LPWSTR sid=nullptr;
      bool safe=GetTokenInformation(token,TokenUser,user.data(),size,&size)&&
          ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid,&sid)&&sid&&UserSid()==sid&&
          GetTokenInformation(token,TokenElevation,&shell_elevation,sizeof(shell_elevation),&bytes)&&!shell_elevation.TokenIsElevated;
      if(sid)LocalFree(sid);
      if(safe){launched=CreateProcessWithTokenW(token,0,exe.c_str(),command.data(),CREATE_NO_WINDOW,nullptr,root.c_str(),&si,&pi);if(!launched)error=GetLastError();}
      CloseHandle(token);
    }else error=GetLastError();
    if(shell)CloseHandle(shell);
  }
  if(launched){CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return true;}return fail(error);
}
inline void StartBroker(const std::filesystem::path& root) {
#ifdef YANVY_TSF_HOST_FIXTURE
  (void)root; // The caller must start a matching isolated broker explicitly.
#else
  auto exe = root / L"YANVY-Server.exe";
  StartUserProcess(exe,L"\""+exe.wstring()+L"\" --serve",root);
#endif
}
}
#include "settings_launch.hpp"
