// Runs a command with an ordinary (non-elevated, medium integrity) token so
// that fixtures which must never run elevated execute in CI even though the
// hosted runner account is an administrator with UAC disabled.
//
//   YANVY-Unelevated-Fixture [--grant <directory>]... -- <program> [arguments]
//
// When the caller is already an ordinary user the command runs unchanged.
// Otherwise a restricted copy of the caller's token is used: the
// Administrators group (and the local-account-and-admin SID) become deny-only,
// all privileges except SeChangeNotify are removed, and the integrity level is
// lowered to Medium. The child's token is checked before it is resumed; if it
// still reports elevation or a non-medium integrity level the runner fails
// (exit 97) instead of letting a fixture silently skip.
// --grant gives the user SID inheritable full control of a work directory
// first (the restricted token can no longer write through the admin group).
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <cstdio>
#include <string>
#include <vector>

namespace {
constexpr int kRunnerFailure=97;
int Fail(const wchar_t* what,DWORD error=GetLastError()){
  fwprintf(stderr,L"unelevated-fixture: %ls failed (%lu)\n",what,error);return kRunnerFailure;
}
struct Handle {
  HANDLE value=nullptr;
  ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
bool TokenElevated(HANDLE token){
  TOKEN_ELEVATION elevation{};DWORD bytes=0;
  return GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&bytes)&&elevation.TokenIsElevated;
}
DWORD IntegrityRid(HANDLE token){
  DWORD bytes=0;GetTokenInformation(token,TokenIntegrityLevel,nullptr,0,&bytes);
  std::vector<BYTE> buffer(bytes?bytes:1);
  if(!GetTokenInformation(token,TokenIntegrityLevel,buffer.data(),bytes,&bytes))return 0;
  auto label=reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buffer.data());
  return *GetSidSubAuthority(label->Label.Sid,*GetSidSubAuthorityCount(label->Label.Sid)-1);
}
bool UserSid(HANDLE token,std::vector<BYTE>& buffer){
  DWORD bytes=0;GetTokenInformation(token,TokenUser,nullptr,0,&bytes);buffer.resize(bytes?bytes:1);
  return GetTokenInformation(token,TokenUser,buffer.data(),bytes,&bytes)!=FALSE;
}
DWORD Grant(const std::wstring& path,PSID user){
  PACL current=nullptr,updated=nullptr;PSECURITY_DESCRIPTOR descriptor=nullptr;
  DWORD error=GetNamedSecurityInfoW(path.c_str(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,&current,nullptr,&descriptor);
  if(error)return error;
  EXPLICIT_ACCESSW access{};
  access.grfAccessPermissions=GENERIC_ALL;access.grfAccessMode=GRANT_ACCESS;access.grfInheritance=SUB_CONTAINERS_AND_OBJECTS_INHERIT;
  access.Trustee.TrusteeForm=TRUSTEE_IS_SID;access.Trustee.TrusteeType=TRUSTEE_IS_USER;access.Trustee.ptstrName=static_cast<LPWSTR>(user);
  error=SetEntriesInAclW(1,&access,current,&updated);
  if(!error)error=SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,updated,nullptr);
  if(updated)LocalFree(updated);
  LocalFree(descriptor);
  return error;
}
std::wstring Quote(const std::wstring& argument){
  if(!argument.empty()&&argument.find_first_of(L" \t\"")==std::wstring::npos)return argument;
  std::wstring quoted=L"\"";size_t slashes=0;
  for(wchar_t c:argument){
    if(c==L'\\'){++slashes;continue;}
    if(c==L'"')quoted.append(slashes*2+1,L'\\');else quoted.append(slashes,L'\\');
    slashes=0;quoted+=c;
  }
  quoted.append(slashes*2,L'\\');quoted+=L'"';return quoted;
}
}  // namespace

int wmain(int argc,wchar_t** argv){
  std::vector<std::wstring> grants;int index=1;
  for(;index<argc;++index){
    const std::wstring option=argv[index];
    if(option==L"--"){++index;break;}
    if(option==L"--grant"&&index+1<argc){grants.push_back(argv[++index]);continue;}
    fwprintf(stderr,L"usage: YANVY-Unelevated-Fixture [--grant <dir>]... -- <program> [args]\n");return kRunnerFailure;
  }
  if(index>=argc){fwprintf(stderr,L"unelevated-fixture: no command\n");return kRunnerFailure;}
  std::wstring command;
  for(int i=index;i<argc;++i){if(!command.empty())command+=L' ';command+=Quote(argv[i]);}

  Handle self;
  if(!OpenProcessToken(GetCurrentProcess(),TOKEN_DUPLICATE|TOKEN_QUERY|TOKEN_ASSIGN_PRIMARY|TOKEN_ADJUST_DEFAULT,&self.value))return Fail(L"OpenProcessToken");
  const bool elevated=TokenElevated(self.value);
  Handle restricted;
  if(elevated){
    std::vector<BYTE> user;if(!UserSid(self.value,user))return Fail(L"TokenUser");
    for(const auto& grant:grants){const DWORD error=Grant(grant,reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid);if(error)return Fail(L"grant",error);}
    PSID admins=nullptr,local_admin=nullptr;
    if(!ConvertStringSidToSidW(L"BA",&admins))return Fail(L"ConvertStringSid(BA)");
    ConvertStringSidToSidW(L"S-1-5-114",&local_admin);
    SID_AND_ATTRIBUTES disabled[2]{{admins,0},{local_admin,0}};
    const BOOL created=CreateRestrictedToken(self.value,DISABLE_MAX_PRIVILEGE,local_admin?2:1,disabled,0,nullptr,0,nullptr,&restricted.value);
    const DWORD error=GetLastError();
    LocalFree(admins);if(local_admin)LocalFree(local_admin);
    if(!created)return Fail(L"CreateRestrictedToken",error);
    PSID medium=nullptr;
    if(!ConvertStringSidToSidW(L"S-1-16-8192",&medium))return Fail(L"ConvertStringSid(ME)");
    TOKEN_MANDATORY_LABEL label{{medium,SE_GROUP_INTEGRITY}};
    const BOOL lowered=SetTokenInformation(restricted.value,TokenIntegrityLevel,&label,sizeof(label)+GetLengthSid(medium));
    const DWORD lower_error=GetLastError();LocalFree(medium);
    if(!lowered)return Fail(L"SetTokenInformation(integrity)",lower_error);
  }

  STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};
  const BOOL launched=elevated
      ?CreateProcessAsUserW(restricted.value,nullptr,command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED,nullptr,nullptr,&startup,&process)
      :CreateProcessW(nullptr,command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED,nullptr,nullptr,&startup,&process);
  if(!launched)return Fail(L"CreateProcess");
  Handle child{process.hProcess},thread{process.hThread};
  {
    Handle token;
    if(!OpenProcessToken(child.value,TOKEN_QUERY,&token.value)){TerminateProcess(child.value,kRunnerFailure);return Fail(L"OpenProcessToken(child)");}
    const DWORD rid=IntegrityRid(token.value);
    if(TokenElevated(token.value)||rid<SECURITY_MANDATORY_MEDIUM_RID||rid>=SECURITY_MANDATORY_HIGH_RID){
      TerminateProcess(child.value,kRunnerFailure);
      fwprintf(stderr,L"unelevated-fixture: child token is not ordinary (elevated=%d integrity=0x%lx)\n",TokenElevated(token.value)?1:0,rid);
      return kRunnerFailure;
    }
  }
  fwprintf(stderr,L"unelevated-fixture: running %ls with an ordinary token%ls\n",argv[index],elevated?L" (restricted from an elevated caller)":L"");
  ResumeThread(thread.value);
  WaitForSingleObject(child.value,INFINITE);
  DWORD code=kRunnerFailure;GetExitCodeProcess(child.value,&code);
  return int(code);
}
