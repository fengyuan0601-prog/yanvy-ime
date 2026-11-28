// SPDX-License-Identifier: BSD-3-Clause
// Developer-only real settings window. All writes use the explicit test folder.
#include "preferences_ui.hpp"
#include <shellapi.h>
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
  int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
  if(!argv||(argc!=1&&argc!=2)){if(argv)LocalFree(argv);return 2;}
  const std::filesystem::path root=argc==2?std::filesystem::path(argv[1]):yanvy::ModuleDir()/L"preview-user-data";LocalFree(argv);
  if(argc==1){std::error_code error;std::filesystem::create_directories(root,error);if(error)return 2;}
  if(!root.is_absolute()||!std::filesystem::is_directory(root))return 2;
  return yanvy::PreferencesUI(instance,show,root);
}
