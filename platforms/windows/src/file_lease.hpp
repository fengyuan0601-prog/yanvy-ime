// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
#include <filesystem>

namespace yanvy {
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
    if(*this)return ERROR_BUSY;
    const auto deadline=GetTickCount64()+timeout;
    for(;;){
      handle_=CreateFileW(path.c_str(),create?GENERIC_READ|GENERIC_WRITE:GENERIC_READ,0,nullptr,
          create?OPEN_ALWAYS:OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
      if(*this){
        BY_HANDLE_FILE_INFORMATION info{};
        if(GetFileInformationByHandle(handle_,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
          return ERROR_SUCCESS;
        Release();return ERROR_ACCESS_DENIED;
      }
      const DWORD error=GetLastError();
      if(error!=ERROR_SHARING_VIOLATION&&error!=ERROR_LOCK_VIOLATION)return error;
      if(GetTickCount64()>=deadline)return ERROR_BUSY;
      Sleep(10);
    }
  }
};
}
