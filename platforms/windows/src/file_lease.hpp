// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <filesystem>
#include <string>

namespace yanvy {
// Only SYSTEM and Administrators may open the machine transaction marker.
// OWNER RIGHTS is limited to READ_CONTROL so a creator cannot regain access
// through implicit owner rights. Ordinary users cannot open the file at all,
// so they cannot hold it exclusively to block an upgrade or uninstall.
inline constexpr wchar_t kMachineTransactionLockSddl[]=L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;RC;;;OW)";
class FileLease {
  HANDLE handle_=INVALID_HANDLE_VALUE;
 public:
  FileLease()=default;
  FileLease(const FileLease&)=delete;
  FileLease& operator=(const FileLease&)=delete;
  ~FileLease(){Release();}
  explicit operator bool()const{return handle_!=INVALID_HANDLE_VALUE;}
  void Release(){if(*this){CloseHandle(handle_);handle_=INVALID_HANDLE_VALUE;}}
  DWORD Acquire(const std::filesystem::path& path,bool create=true,DWORD timeout=0){
    return AcquireWith(path,create,timeout,nullptr);
  }
  // Exclusive lease whose file carries `sddl` as a protected DACL. A file that
  // already exists (for example created by an older release with an inherited
  // ACL) has the protected DACL applied once this lease is held.
  DWORD AcquireProtected(const std::filesystem::path& path,const wchar_t* sddl=kMachineTransactionLockSddl,DWORD timeout=0){
    return AcquireWith(path,true,timeout,sddl);
  }
 private:
  DWORD AcquireWith(const std::filesystem::path& path,bool create,DWORD timeout,const wchar_t* sddl){
    if(*this)return ERROR_BUSY;
    PSECURITY_DESCRIPTOR descriptor=nullptr;
    if(sddl&&!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl,SDDL_REVISION_1,&descriptor,nullptr))return GetLastError();
    struct Free{PSECURITY_DESCRIPTOR value;~Free(){if(value)LocalFree(value);}} free_descriptor{descriptor};
    SECURITY_ATTRIBUTES security{sizeof(security),descriptor,FALSE};
    const DWORD access=(create?GENERIC_READ|GENERIC_WRITE:GENERIC_READ)|(sddl?WRITE_DAC|READ_CONTROL:0);
    const auto deadline=GetTickCount64()+timeout;
    for(;;){
      handle_=CreateFileW(path.c_str(),access,0,sddl?&security:nullptr,
          create?OPEN_ALWAYS:OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
      const DWORD opened=GetLastError();
      if(*this){
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(handle_,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){
          Release();return ERROR_ACCESS_DENIED;
        }
        if(sddl&&opened==ERROR_ALREADY_EXISTS){
          BOOL present=FALSE,defaulted=FALSE;PACL acl=nullptr;
          DWORD protect=ERROR_INVALID_SECURITY_DESCR;
          if(GetSecurityDescriptorDacl(descriptor,&present,&acl,&defaulted)&&present)
            protect=SetSecurityInfo(handle_,SE_FILE_OBJECT,DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,nullptr,nullptr,acl,nullptr);
          if(protect!=ERROR_SUCCESS){Release();return protect;}
        }
        return ERROR_SUCCESS;
      }
      if(opened!=ERROR_SHARING_VIOLATION&&opened!=ERROR_LOCK_VIOLATION)return opened;
      if(GetTickCount64()>=deadline)return ERROR_BUSY;
      Sleep(10);
    }
  }
};
}
