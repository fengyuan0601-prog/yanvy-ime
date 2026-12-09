// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "common.hpp"
#include "version.hpp"
#include "machine_store.hpp"
namespace yanvy {
// The default dictionary location is always under the user's LocalAppData.
inline std::filesystem::path SelectDefaultInstall(const std::filesystem::path& local){
  return local/L"Programs"/L"YANVY"/kRuntimeDirectory;
}
inline std::filesystem::path ResolveInstallPath(const std::filesystem::path& selected){
  const auto name=selected.filename().wstring();
  if(VersionDirectoryName(name)&&_wcsicmp(selected.parent_path().filename().c_str(),L"YANVY")==0)return selected.parent_path()/kRuntimeDirectory;
  if(_wcsicmp(selected.filename().c_str(),L"YANVY")==0)return selected/kRuntimeDirectory;
  return selected/L"YANVY"/kRuntimeDirectory;
}
inline std::filesystem::path SelectExistingInstallData(const std::filesystem::path& fallback,const std::filesystem::path& previous_runtime,const std::filesystem::path& current_runtime,const std::filesystem::path& previous_data,bool verified){
  return verified&&SameMachinePath(previous_runtime,current_runtime)?previous_data:fallback;
}
inline std::filesystem::path ResolveSelectedInstallPath(const std::filesystem::path& selected,bool empty,bool reusable){
  return empty||reusable?selected:ResolveInstallPath(selected);
}
bool ValidInstallPath(const std::filesystem::path& path);
int InstallerUI(HINSTANCE instance,bool uninstall,bool preview,int show,DWORD startup_error=0);
int RenderInstaller(HINSTANCE instance,const std::filesystem::path& output,UINT dpi,int page);
}
