// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>

namespace yanvy {
inline constexpr wchar_t kUninstallKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\YANVY";
inline constexpr wchar_t kLegacyUninstallKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\YANVY-dev";
inline constexpr wchar_t kRunKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
// Exit status used by the elevated worker and shown by the public UI when an
// older installer is started over a newer registered installation.
inline constexpr DWORD kDowngradeRefused=44;
inline LSTATUS ReadInstallLocation(wchar_t* path,DWORD bytes){
  constexpr DWORD flags=RRF_RT_REG_SZ|RRF_SUBKEY_WOW6464KEY;
  DWORD length=bytes;
  auto result=RegGetValueW(HKEY_LOCAL_MACHINE,kUninstallKey,L"InstallLocation",flags,nullptr,path,&length);
  if(result==ERROR_FILE_NOT_FOUND||result==ERROR_PATH_NOT_FOUND){
    length=bytes;
    result=RegGetValueW(HKEY_LOCAL_MACHINE,kLegacyUninstallKey,L"InstallLocation",flags,nullptr,path,&length);
  }
  return result;
}
inline LSTATUS RemoveRunEntry(HKEY run,const wchar_t* name){
  auto result=RegDeleteValueW(run,name);
  return result==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:result;
}

// ---- Release ordering --------------------------------------------------
// A registered build is described by "<semver>[-build.<a.b.c.d>]", which is
// the runtime directory name. Prerelease identifiers follow SemVer 2.0.
struct ReleaseIdentity {
  unsigned long core[3]{};
  std::vector<std::wstring> prerelease;
  std::vector<unsigned long> build;
};
inline bool ParseNumber(const std::wstring& text,unsigned long& value){
  if(text.empty()||text.size()>9)return false;
  value=0;for(wchar_t c:text){if(c<L'0'||c>L'9')return false;value=value*10+(c-L'0');}
  return true;
}
inline std::vector<std::wstring> SplitDots(const std::wstring& text){
  std::vector<std::wstring> parts;size_t start=0;
  for(;;){const auto end=text.find(L'.',start);parts.push_back(text.substr(start,end==std::wstring::npos?end:end-start));if(end==std::wstring::npos)break;start=end+1;}
  return parts;
}
inline bool ParseReleaseIdentity(std::wstring text,ReleaseIdentity& result){
  result=ReleaseIdentity{};
  const auto marker=text.rfind(L"-build.");
  if(marker!=std::wstring::npos){
    for(const auto& part:SplitDots(text.substr(marker+7))){unsigned long n=0;if(!ParseNumber(part,n))return false;result.build.push_back(n);}
    if(result.build.empty()||result.build.size()>4)return false;
    text.resize(marker);
  }
  const auto dash=text.find(L'-');
  const auto core=SplitDots(text.substr(0,dash));
  if(core.size()!=3)return false;
  for(size_t i=0;i<3;++i)if(!ParseNumber(core[i],result.core[i]))return false;
  if(dash!=std::wstring::npos){
    result.prerelease=SplitDots(text.substr(dash+1));
    for(const auto& part:result.prerelease){
      if(part.empty())return false;
      for(wchar_t c:part)if(!((c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||c==L'-'))return false;
    }
  }
  return true;
}
// <0: a older than b, 0: same release and build, >0: a newer than b.
inline int CompareReleaseIdentity(const ReleaseIdentity& a,const ReleaseIdentity& b){
  for(size_t i=0;i<3;++i)if(a.core[i]!=b.core[i])return a.core[i]<b.core[i]?-1:1;
  if(a.prerelease.empty()!=b.prerelease.empty())return a.prerelease.empty()?1:-1;
  for(size_t i=0;i<a.prerelease.size()&&i<b.prerelease.size();++i){
    unsigned long x=0,y=0;const bool nx=ParseNumber(a.prerelease[i],x),ny=ParseNumber(b.prerelease[i],y);
    if(nx&&ny){if(x!=y)return x<y?-1:1;continue;}
    if(nx!=ny)return nx?-1:1;
    const int order=a.prerelease[i].compare(b.prerelease[i]);if(order)return order<0?-1:1;
  }
  if(a.prerelease.size()!=b.prerelease.size())return a.prerelease.size()<b.prerelease.size()?-1:1;
  // Only compare build numbers when both identify one; an older directory
  // without a build suffix is the same release, never a newer one.
  if(!a.build.empty()&&!b.build.empty())
    for(size_t i=0;i<a.build.size()||i<b.build.size();++i){
      const auto x=i<a.build.size()?a.build[i]:0,y=i<b.build.size()?b.build[i]:0;
      if(x!=y)return x<y?-1:1;
    }
  return 0;
}
// Returns S_OK when installing `current` over the registered build is allowed
// (fresh install, upgrade or same-build repair), and kDowngradeRefused when the
// registered build is newer. Unparseable registrations are never treated as
// newer so a damaged legacy entry cannot block a repair install.
inline DWORD CheckInstallOrder(const std::wstring& registered_location,const std::wstring& registered_version,const std::wstring& current){
  ReleaseIdentity mine;if(!ParseReleaseIdentity(current,mine))return ERROR_SUCCESS;
  ReleaseIdentity installed;
  const auto leaf=std::filesystem::path(registered_location).filename().wstring();
  if(!ParseReleaseIdentity(leaf,installed)&&!ParseReleaseIdentity(registered_version,installed))return ERROR_SUCCESS;
  return CompareReleaseIdentity(installed,mine)>0?kDowngradeRefused:ERROR_SUCCESS;
}
inline DWORD CheckRegisteredInstallOrder(const std::wstring& current,std::wstring* registered_version=nullptr){
  wchar_t location[32768]{};DWORD bytes=sizeof(location);
  const LSTATUS read=ReadInstallLocation(location,bytes);
  if(read!=ERROR_SUCCESS)return ERROR_SUCCESS;
  wchar_t version[256]{};
  for(const auto* key:{kUninstallKey,kLegacyUninstallKey}){
    DWORD length=sizeof(version);
    if(RegGetValueW(HKEY_LOCAL_MACHINE,key,L"DisplayVersion",RRF_RT_REG_SZ|RRF_SUBKEY_WOW6464KEY,nullptr,version,&length)==ERROR_SUCCESS)break;
    version[0]=0;
  }
  if(registered_version)*registered_version=version[0]?std::wstring(version):std::filesystem::path(location).filename().wstring();
  return CheckInstallOrder(location,version,current);
}

// ---- Login startup entries ---------------------------------------------
// Extract the executable of a Run command. Only the quoted form written by
// EnableUserProfile and an unquoted path without spaces are recognized.
inline std::filesystem::path RunCommandExecutable(const std::wstring& command){
  if(command.empty())return {};
  if(command.front()==L'"'){const auto end=command.find(L'"',1);return end==std::wstring::npos?std::filesystem::path{}:std::filesystem::path(command.substr(1,end-1));}
  return std::filesystem::path(command.substr(0,command.find(L' ')));
}
// A startup entry belongs to `runtime` when it launches that build's server.
// An entry whose server executable no longer exists is stale for every build.
// Any other value is left alone: it may point at a newer or another build.
inline bool RunEntryRemovable(const std::wstring& command,const std::filesystem::path& runtime){
  const auto executable=RunCommandExecutable(command);
  if(executable.empty()||!executable.is_absolute()||_wcsicmp(executable.filename().c_str(),L"YANVY-Server.exe")!=0)return false;
  if(!runtime.empty()&&_wcsicmp(executable.parent_path().c_str(),runtime.c_str())==0)return true;
  const DWORD attributes=GetFileAttributesW(executable.c_str());
  if(attributes!=INVALID_FILE_ATTRIBUTES)return false;
  const DWORD error=GetLastError();
  return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND;
}
inline LSTATUS RemoveRunEntryFor(HKEY run,const wchar_t* name,const std::filesystem::path& runtime){
  wchar_t value[32768]{};DWORD bytes=sizeof(value);
  const LSTATUS read=RegGetValueW(run,nullptr,name,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ|RRF_NOEXPAND,nullptr,value,&bytes);
  if(read==ERROR_FILE_NOT_FOUND||read==ERROR_PATH_NOT_FOUND)return ERROR_SUCCESS;
  if(read!=ERROR_SUCCESS)return read;
  return RunEntryRemovable(value,runtime)?RemoveRunEntry(run,name):ERROR_SUCCESS;
}
// Removes this user's YANVY startup entries that launch the removed build.
inline LSTATUS RemoveOwnedRunEntries(HKEY root,const std::filesystem::path& runtime){
  HKEY run=nullptr;
  LSTATUS result=RegOpenKeyExW(root,kRunKey,0,KEY_QUERY_VALUE|KEY_SET_VALUE,&run);
  if(result==ERROR_FILE_NOT_FOUND||result==ERROR_PATH_NOT_FOUND)return ERROR_SUCCESS;
  if(result!=ERROR_SUCCESS)return result;
  result=RemoveRunEntryFor(run,L"YANVY",runtime);
  const LSTATUS legacy=RemoveRunEntryFor(run,L"YANVY-dev",runtime);if(result==ERROR_SUCCESS)result=legacy;
  RegCloseKey(run);return result;
}
// Elevated uninstall only: other accounts whose profiles are currently loaded
// (signed-in or fast-user-switched) get the same exact-build cleanup. Unloaded
// profiles are never mounted; their entry points at a missing file, which
// Windows skips at sign-in, and is removed by that user's next setup run.
inline void RemoveLoadedProfileRunEntries(const std::filesystem::path& runtime){
  for(DWORD index=0;;++index){
    wchar_t name[256]{};DWORD length=DWORD(std::size(name));
    const LSTATUS listed=RegEnumKeyExW(HKEY_USERS,index,name,&length,nullptr,nullptr,nullptr,nullptr);
    if(listed==ERROR_NO_MORE_ITEMS)break;
    if(listed!=ERROR_SUCCESS)continue;
    const std::wstring sid(name,length);
    // Ordinary local/domain accounts only; skip *_Classes and service hives.
    if(sid.rfind(L"S-1-5-21-",0)!=0||sid.find(L'_')!=std::wstring::npos)continue;
    HKEY hive=nullptr;
    if(RegOpenKeyExW(HKEY_USERS,name,0,KEY_READ,&hive)!=ERROR_SUCCESS)continue;
    RemoveOwnedRunEntries(hive,runtime);RegCloseKey(hive);
  }
}
}
