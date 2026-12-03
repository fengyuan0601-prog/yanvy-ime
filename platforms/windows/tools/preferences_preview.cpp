// SPDX-License-Identifier: BSD-3-Clause
// Developer-only real settings window. All writes use the explicit test folder.
#include "preferences_ui.hpp"
#include "local_learning.hpp"
#include <shellapi.h>
#include <objbase.h>
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
  int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
  if(!argv||(argc!=1&&argc!=2&&argc!=3&&argc!=4)){if(argv)LocalFree(argv);return 2;}
  const bool seed=argc==4&&std::wstring(argv[1])==L"--seed";
  const bool exercise=argc==3&&std::wstring(argv[1])==L"--exercise";
  const bool demonstration=exercise||(argc==3&&std::wstring(argv[1])==L"--demo");
  if((argc==4&&!seed)||(argc==3&&!demonstration)){LocalFree(argv);return 2;}
  const auto count=seed?_wtoi(argv[3]):0;
  const std::filesystem::path root=seed||demonstration?std::filesystem::path(argv[2]):
      argc==2?std::filesystem::path(argv[1]):yanvy::ModuleDir()/L"preview-user-data";
  LocalFree(argv);
  if(!root.is_absolute()||!yanvy::PlainLocalPath(root)||root.root_name()!=yanvy::ModuleDir().root_name())return 2;
  auto normal=[](const std::filesystem::path& path){
    auto value=path.lexically_normal().wstring();
    if(!value.empty())CharLowerBuffW(value.data(),DWORD(value.size()));
    return value+L"\\";
  };
  const auto local=normal(yanvy::UserDataRoot()),selected=normal(root);
  if(local==L"\\"||selected.rfind(local,0)==0||local.rfind(selected,0)==0)return 2;
  if(seed){
    if(count<0||count>5000||std::filesystem::exists(root)||!std::filesystem::create_directory(root))return 2;
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 3;
    std::vector<yanvy::LearnedPhrase> values;values.reserve(size_t(count));
    for(int i=0;i<count;++i){
      auto label=i==0?std::wstring(L"会议纪要已整理"):i==1?std::wstring(L"会议时间待确认"):
          L"验收用词句 "+std::to_wstring(i+1);
      const bool manual=i!=1;
      values.push_back({1,uint32_t(i<2?12:1),uint64_t(count-i),manual,i==0?"nihao":i==1?"shijian":"yanshou",yanvy::Utf8(label.c_str())});
    }
    const bool ok=yanvy::LocalLearning(root).SeedPreview(std::move(values));
    CoUninitialize();return ok?0:4;
  }
  if(argc==1){std::error_code error;std::filesystem::create_directories(root,error);if(error)return 2;}
  if(!root.is_absolute()||!std::filesystem::is_directory(root))return 2;
  return yanvy::PreferencesUI(instance,show,root,demonstration,exercise);
}
