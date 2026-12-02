// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>

namespace yanvy {
inline constexpr wchar_t kUninstallKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\YANVY";
inline constexpr wchar_t kLegacyUninstallKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\YANVY-dev";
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
}
