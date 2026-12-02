// SPDX-License-Identifier: BSD-3-Clause
#include "common.hpp"
#include "ime_core.hpp"
#include "runtime_profile.hpp"
#include "personalized_engine.hpp"
#include "version.hpp"
#include <algorithm>
#include <array>
#include <shellapi.h>
#include <cwctype>

namespace {
template<size_t N> void Copy(wchar_t (&dest)[N], const std::string& source) {
  auto text = yanvy::Wide(source);
  const auto size = std::min(N - 1, text.size());
  std::copy_n(text.data(), size, dest);
  dest[size] = 0;
}
yanvy::Response Pack(const ime::Snapshot& state) {
  yanvy::Response r;
  r.ok = yanvy::kResponseOk;
  r.handled = state.handled;
  r.page = state.page;
  r.highlighted = state.highlighted;
  r.last_page = state.last_page;
  r.cursor = uint32_t(yanvy::Wide(state.preedit.substr(0, std::min<size_t>(std::max(0, state.cursor), state.preedit.size()))).size());
  Copy(r.input, state.input);
  Copy(r.preedit, state.preedit);
  Copy(r.commit, state.commit);
  r.count = uint32_t(std::min<size_t>(10, state.candidates.size()));
  for (size_t i = 0; i < r.count; ++i) Copy(r.candidates[i], state.candidates[i]);
  return r;
}
// Serve older, ABI-compatible clients through the current broker. Each alias
// uses the same per-user/session ACL and forwards in memory only. A still
// running old broker keeps ownership of its pipe until it exits; no takeover.
struct LegacyBridge {
  unsigned version = 0;
  HANDLE stop = nullptr;
  SECURITY_ATTRIBUTES* security = nullptr;
  HANDLE thread = nullptr;
  static DWORD WINAPI Run(void* value) {
    auto& self = *static_cast<LegacyBridge*>(value);
    const auto name = yanvy::ObjectNameForVersion(L"\\\\.\\pipe\\",self.version);
    HANDLE pipe=INVALID_HANDLE_VALUE;
    while (WaitForSingleObject(self.stop,0) != WAIT_OBJECT_0) {
      if(pipe==INVALID_HANDLE_VALUE)pipe = CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
          PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,
          sizeof(yanvy::Response),sizeof(yanvy::Request),500,self.security);
      if (pipe == INVALID_HANDLE_VALUE) { if (WaitForSingleObject(self.stop,500)==WAIT_OBJECT_0) break; continue; }
      OVERLAPPED ov{};ov.hEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
      if (!ov.hEvent) break;
      BOOL connected=ConnectNamedPipe(pipe,&ov);const DWORD error=GetLastError();
      if (!connected&&error==ERROR_PIPE_CONNECTED) connected=TRUE;
      if (!connected&&error==ERROR_IO_PENDING) {
        HANDLE waiters[]={self.stop,ov.hEvent};
        connected=WaitForMultipleObjects(2,waiters,FALSE,INFINITE)==WAIT_OBJECT_0+1;
        if (!connected) { CancelIoEx(pipe,&ov);DWORD ignored=0;GetOverlappedResult(pipe,&ov,&ignored,TRUE); }
      }
      CloseHandle(ov.hEvent);
      if (connected) {
        yanvy::Request request;yanvy::Response response;
        if (yanvy::Transfer(pipe,&request,sizeof(request),false,1000) &&
            request.magic==yanvy::kMagic && request.version==yanvy::kProtocol && request.schema<ime::kSchemaCount) {
          // Loaded older clients can keep typing, but cannot confirm writes
          // inside a current TSF edit. They use the fixed dictionary.
          if (request.op <= yanvy::Op::OpenSettings) {
            if (request.op == yanvy::Op::Key) request.modifiers &= ~yanvy::kLearningAllowed;
            yanvy::Call(request,response);
          }
          if (yanvy::Transfer(pipe,&response,sizeof(response),true)) {
            BYTE ack=0;yanvy::Transfer(pipe,&ack,sizeof(ack),false);
          }
        }
      }
      DisconnectNamedPipe(pipe);
    }
    if(pipe!=INVALID_HANDLE_VALUE)CloseHandle(pipe);
    return 0;
  }
};
struct LegacyBridges {
  HANDLE stop;
  std::array<LegacyBridge,yanvy::kBrokerVersion-yanvy::kFirstCompatibleBroker> items{};
  bool Start(SECURITY_ATTRIBUTES* security) {
    for (size_t i=0;i<items.size();++i) {
      items[i].version=unsigned(i+yanvy::kFirstCompatibleBroker);items[i].stop=stop;items[i].security=security;
      items[i].thread=CreateThread(nullptr,0,LegacyBridge::Run,&items[i],0,nullptr);
      if (!items[i].thread) return false;
    }
    return true;
  }
  ~LegacyBridges() {
    SetEvent(stop);
    for (auto& item:items) if (item.thread) { WaitForSingleObject(item.thread,INFINITE);CloseHandle(item.thread); }
  }
};
int Serve(const std::filesystem::path& test_profile = {}) {
  const auto sid = yanvy::UserSid();
  if (sid.empty()) return 2;
  PSECURITY_DESCRIPTOR sd = nullptr;
  // Local user only, remote clients rejected. The low integrity label permits
  // the same user's sandboxed desktop renderer to connect; no network socket.
  const std::wstring sddl = L"D:P(A;;GA;;;SY)(A;;GA;;;" + sid + L")S:(ML;;NW;;;LW)";
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return 3;
  SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
  PSECURITY_DESCRIPTOR control_sd=nullptr;
  if(!ConvertStringSecurityDescriptorToSecurityDescriptorW((L"D:P(A;;GA;;;SY)(A;;GA;;;"+sid+L")S:(ML;;NW;;;ME)").c_str(),
      SDDL_REVISION_1,&control_sd,nullptr)){LocalFree(sd);return 3;}
  struct FreeControl { HLOCAL value; ~FreeControl(){LocalFree(value);} } free_control{control_sd};
  SECURITY_ATTRIBUTES control{sizeof(control),control_sd,FALSE};
  HANDLE singleton = CreateMutexW(&control, TRUE, yanvy::ObjectName(L"Local\\Broker-").c_str());
  DWORD mutex_error = GetLastError();
  if (!singleton || mutex_error == ERROR_ALREADY_EXISTS) {
    if (singleton) CloseHandle(singleton);
    LocalFree(sd);
    return 0;
  }
  HANDLE stop = CreateEventW(&control, TRUE, FALSE, yanvy::ObjectName(L"Local\\Stop-").c_str());
  if(!stop||GetLastError()==ERROR_ALREADY_EXISTS){
    if(stop)CloseHandle(stop);
    ReleaseMutex(singleton);CloseHandle(singleton);LocalFree(sd);return 3;
  }
  int result = 0;
  try {
    const auto root = yanvy::ModuleDir();
    const auto data_root=yanvy::InstalledDataRoot(root);
    if(data_root.empty())throw std::runtime_error("Invalid installed data location.");
    auto user=yanvy::UserDataRoot();
    auto profile=test_profile.empty()?user/yanvy::kVersion/L"profile":test_profile;
    if(test_profile.empty()&&user.empty())throw std::runtime_error("User data directory unavailable.");
    auto lock_name=std::wstring(L"Global\\YANVY.Profile.")+sid;
    HANDLE profile_lock=CreateMutexW(nullptr,FALSE,lock_name.c_str());
    if(!profile_lock)throw std::runtime_error("Cannot lock user profile.");
    DWORD wait=WaitForSingleObject(profile_lock,30000);
    if(wait!=WAIT_OBJECT_0&&wait!=WAIT_ABANDONED){CloseHandle(profile_lock);throw std::runtime_error("Cannot lock user profile.");}
    struct LockGuard{HANDLE handle;~LockGuard(){if(handle){ReleaseMutex(handle);CloseHandle(handle);}}} guard{profile_lock};
    yanvy::PrepareUserProfile(data_root,profile);
    ime::Engine rime((data_root / L"data").u8string(), profile.u8string());
    yanvy::PersonalizedEngine engine(rime,test_profile.empty()?user:test_profile.parent_path());
    ReleaseMutex(profile_lock);CloseHandle(profile_lock);guard.handle=nullptr;
    // Windows owns the input indicator and the TSF Chinese/English button.
    // The engine must not create a second, independent notification icon.
    LegacyBridges bridges{stop};
    if (!bridges.Start(&sa)) { SetEvent(stop);result=5; }
    GUID owner{};
    std::string schema = "wubi86";
    struct PipeGuard { HANDLE value=INVALID_HANDLE_VALUE; ~PipeGuard(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);} } listener;
    while (WaitForSingleObject(stop, 0) != WAIT_OBJECT_0) {
      if(listener.value==INVALID_HANDLE_VALUE)listener.value = CreateNamedPipeW(yanvy::PipeName().c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
          PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
          sizeof(yanvy::Response), sizeof(yanvy::Request), 500, &sa);
      const HANDLE pipe=listener.value;
      if(pipe==INVALID_HANDLE_VALUE){
        if(WaitForSingleObject(stop,250)==WAIT_OBJECT_0)break;
        continue;
      }
      OVERLAPPED ov{};
      ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
      if(!ov.hEvent){result=4;break;}
      BOOL connected = ConnectNamedPipe(pipe, &ov);
      const DWORD error = GetLastError();
      if (!connected && error == ERROR_PIPE_CONNECTED) connected = TRUE;
      if (!connected && error == ERROR_IO_PENDING) {
        HANDLE handles[] = {stop, ov.hEvent};
        connected = WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_OBJECT_0 + 1;
      }
      if (!connected && error == ERROR_IO_PENDING) {
        CancelIoEx(pipe, &ov);
        DWORD ignored = 0;
        GetOverlappedResult(pipe, &ov, &ignored, TRUE);
      }
      CloseHandle(ov.hEvent);
      if (connected) {
        yanvy::Request q;
        yanvy::Response r;
        if (yanvy::Transfer(pipe, &q, sizeof(q), false, 1000) &&
            q.magic == yanvy::kMagic && q.version == yanvy::kProtocol && q.schema < ime::kSchemaCount) {
          try {
            const bool owns = IsEqualGUID(q.owner, owner);
            if (q.op == yanvy::Op::OpenSettings) {
              r = yanvy::SettingsLaunchResponse(q,root);
            } else if (q.op == yanvy::Op::Focus) {
              if (!owns) engine.Clear();
              owner = q.owner;
              const std::string wanted = ime::kSchemaIds[q.schema];
              if (schema != wanted) { engine.SelectSchema(wanted); schema = wanted; }
              r = Pack(engine.State());
            } else if (q.op == yanvy::Op::Clear) {
              r = Pack(owns ? engine.Clear() : ime::Snapshot{});
            } else if (owns && q.op == yanvy::Op::State) {
              r = Pack(engine.State());
            } else if (owns && q.op == yanvy::Op::ConfirmCommit && q.key &&
                       q.key <= yanvy::kKeyCodeMask && !q.modifiers) {
              if (engine.Confirm(uint16_t(q.key))) r.ok = yanvy::kResponseOk;
            } else if (owns && !(q.modifiers & ~(yanvy::kRimeModifiers|yanvy::kLearningAllowed)) &&
                       (q.op == yanvy::Op::Input || q.op == yanvy::Op::Select ||
                        (q.op == yanvy::Op::Key && q.key <= yanvy::kKeyCodeMask))) {
              const int key = int(q.key & yanvy::kKeyCodeMask);
              const auto receipt = uint16_t(q.key >> 16);
              const auto modifiers = q.op == yanvy::Op::Key ? q.modifiers & yanvy::kRimeModifiers : q.modifiers;
              const auto input = q.op == yanvy::Op::Select
                  ? engine.Select(key, modifiers, receipt) : engine.Key(key, modifiers, receipt);
              const auto& state = input.state;
              if (state.input.size() > 1023 || state.preedit.size() > 2047 || state.commit.size() > 8191) {
                engine.Clear();
              } else {
                r = Pack(state);
                if (q.op != yanvy::Op::Key) {
                  if (input.confirm_learning) r.ok |= yanvy::kConfirmLearning;
                  if (input.select_again) r.ok |= yanvy::kSelectAgain;
                }
              }
            }
          } catch (...) {
            engine.Clear();
            // Only the failure category is returned; no input or exception log.
          }
          yanvy::Transfer(pipe, &r, sizeof(r), true);
          BYTE ack = 0;
          yanvy::Transfer(pipe, &ack, sizeof(ack), false);
        }
      }
      DisconnectNamedPipe(pipe);
    }
  } catch (...) { result = 5; }
  if (stop) CloseHandle(stop);
  ReleaseMutex(singleton);
  CloseHandle(singleton);
  LocalFree(sd);
  return result;
}
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  int argc = 0;
  auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  const std::wstring option = argc > 1 ? argv[1] : L"--serve";
  std::filesystem::path test_profile;
#ifdef YANVY_BROKER_FIXTURE
  if(option==L"--serve-test"&&argc==4){test_profile=argv[2];yanvy::test_object_suffix=argv[3];}
  if(option==L"--stop-test"&&argc==3)yanvy::test_object_suffix=argv[2];
  if(option==L"--serve-test"||option==L"--stop-test") {
    const auto& suffix=yanvy::test_object_suffix;
    if (suffix.size()!=32 || !std::all_of(suffix.begin(),suffix.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f');})) {
      LocalFree(argv);return 1;
    }
  }
#endif
  LocalFree(argv);
  if(option==L"--serve"&&IsUserAnAdmin()){
    const auto root=yanvy::ModuleDir(),exe=root/L"YANVY-Server.exe";
    return yanvy::StartUserProcess(exe,L"\""+exe.wstring()+L"\" --serve",root)?0:5;
  }
  if (option == L"--stop"
#ifdef YANVY_BROKER_FIXTURE
      || (option == L"--stop-test" && !yanvy::test_object_suffix.empty())
#endif
  ) {
    HANDLE stop = OpenEventW(EVENT_MODIFY_STATE, FALSE, yanvy::ObjectName(L"Local\\Stop-").c_str());
    if (stop) { SetEvent(stop); CloseHandle(stop); }
    return 0;
  }
  if (option == L"--check") {
    try {
      auto root = yanvy::ModuleDir();
      ime::Engine engine((root / L"data").u8string(), (root / L"profile").u8string());
      return engine.TypeAscii("wqvb").candidates.empty() ? 6 : 0;
    } catch (const std::filesystem::filesystem_error&) { return 7; }
    catch (const std::exception& error) {
      // Return categories only: never write paths or input to diagnostics.
      const std::string reason=error.what();
      if(reason=="Refusing reparse point in protected data path."||reason=="Refusing symlink in protected data path.")return 8;
      if(reason=="Refusing profile: trusted source or no-learning patch was modified."||
         reason=="Required trusted data file is missing."||reason=="Refusing unexpected shared data, configuration, or script."||
         reason=="Refusing unexpected user schema, script, or saved dictionary.")return 9;
      if(reason=="Missing default configuration."||reason=="Required schema did not deploy."||
         reason=="Refusing schema: approved components or no-learning policy differ."||
         reason=="Refusing default configuration: approved schema list or startup policy differ.")return 10;
      return 5;
    } catch (...) { return 5; }
  }
#ifdef YANVY_BROKER_FIXTURE
  if(option==L"--serve-test"&&!test_profile.empty())return Serve(test_profile);
#endif
  return option == L"--serve" ? Serve() : 1;
}
