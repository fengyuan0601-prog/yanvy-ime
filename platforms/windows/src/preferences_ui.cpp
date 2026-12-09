// SPDX-License-Identifier: BSD-3-Clause
#include "preferences_ui.hpp"
#include "candidate_view.hpp"
#include "ui_controls.hpp"
#include "local_learning.hpp"
#include <uxtheme.h>
#include <commctrl.h>
#include <shellapi.h>
#include <objbase.h>
#include <imm.h>
#include <array>
#include <chrono>
#include <future>
#include <optional>
#include <fstream>

namespace yanvy {
namespace {
enum {NavInput=101,NavAppearance,NavLearning,NavAbout,SaveButton,ResetButton,HelpButton,FontBox=112,ThemeBox,
  LearningToggle=130,PhraseList,AddPhrase,DeletePhrase,ClearPhrases,OpenLearningFolder,RefreshPhrases,LearningFields,ShiftToggle,
  PhraseSearch=150,PhraseFilter,PhraseSort,PhrasePanel,PhraseSchemaLabel,PhraseSchema,PhraseCodeLabel,
  PhraseCode,PhraseTextLabel,PhraseText,PhraseFeedback,PhraseCancel,PhraseAction};
struct Preferences {
  Appearance display;uint32_t schema=1,pinyin=1,double_schema=2;
  bool learning=false,ordinary_fields=false,shift_toggle=false;
  bool Equals(const Preferences& other)const{return display.font_size==other.display.font_size&&display.theme==other.display.theme&&schema==other.schema&&pinyin==other.pinyin&&double_schema==other.double_schema&&learning==other.learning&&ordinary_fields==other.ordinary_fields&&shift_toggle==other.shift_toggle;}
};
enum class LearningWrite { preserve, change, only, reset, invalidate };
bool SavePreferences(const std::filesystem::path& ini,const Preferences& value,bool apply_input=false,
    LearningWrite learning=LearningWrite::change){
  const bool write_learning=learning!=LearningWrite::preserve&&learning!=LearningWrite::invalidate;
  const bool learning_only=learning==LearningWrite::only||learning==LearningWrite::reset||learning==LearningWrite::invalidate;
  return LocalLearning::UpdateSettings(ini.parent_path(),[&]{
  GUID guid{};wchar_t name[64]{};if(FAILED(CoCreateGuid(&guid)))return false;StringFromGUID2(guid,name,64);
  auto temporary=ini.parent_path()/(std::wstring(L"settings-pending-")+name+L".ini");
  if(!CopyFileW(ini.c_str(),temporary.c_str(),TRUE)&&GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
  auto size=std::to_wstring(value.display.font_size),theme=std::to_wstring(value.display.theme),schema=std::to_wstring(value.schema),pinyin=std::to_wstring(value.pinyin),double_schema=std::to_wstring(value.double_schema);
  bool ok=learning_only||(WritePrivateProfileStringW(L"display",L"font_size",size.c_str(),temporary.c_str())&&
      WritePrivateProfileStringW(L"display",L"theme",theme.c_str(),temporary.c_str())&&
      WritePrivateProfileStringW(L"input",L"schema",schema.c_str(),temporary.c_str())&&
      WritePrivateProfileStringW(L"input",L"pinyin_schema",pinyin.c_str(),temporary.c_str())&&WritePrivateProfileStringW(L"input",L"double_schema",double_schema.c_str(),temporary.c_str())&&
      WritePrivateProfileStringW(L"input",L"shift_toggle",value.shift_toggle?L"1":L"0",temporary.c_str())&&
      WritePrivateProfileStringW(L"learning",L"ordinary_fields",value.ordinary_fields?L"1":L"0",temporary.c_str()));
  if(ok&&write_learning)ok=WritePrivateProfileStringW(L"learning",L"enabled",value.learning?L"1":L"0",temporary.c_str())!=FALSE;
  const bool learning_changed=learning==LearningWrite::invalidate||learning==LearningWrite::reset||
      (write_learning&&LearningEnabled(ini.parent_path())!=value.learning);
  if(ok&&learning_changed)ok=WritePrivateProfileStringW(L"learning",L"change_id",name,temporary.c_str())!=FALSE;
  if(ok&&apply_input)ok=WritePrivateProfileStringW(L"input",L"change_id",name,temporary.c_str())!=FALSE;
  if(ok)ok=MoveFileExW(temporary.c_str(),ini.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
  if(!ok)DeleteFileW(temporary.c_str());
  WritePrivateProfileStringW(nullptr,nullptr,nullptr,ini.c_str());return ok;
  });
}
bool EnsureUserSettings(const std::filesystem::path& install,const std::filesystem::path& user){
  if(user.empty()||!PlainLocalPath(user))return false;
  if(user==UserDataRoot())MigrateLegacyUserData(user);
  std::error_code error;std::filesystem::create_directories(user,error);if(error)return false;
  auto ini=user/L"settings.ini",initial=install/L"settings.ini";
  bool exists=std::filesystem::exists(ini,error);if(error)return false;
  bool has_initial=std::filesystem::exists(initial,error);if(error)return false;
  if(!exists&&has_initial){std::filesystem::copy_file(initial,ini,std::filesystem::copy_options::skip_existing,error);if(error)return false;}
  return true;
}
#include "phrase_dialog.hpp"
#include "preferences_surface.hpp"

}
int ApplyInputScheme(const std::filesystem::path& install,const std::filesystem::path& user,uint32_t schema){
  if(schema>=ime::kSchemaCount)return ERROR_INVALID_PARAMETER;
  if(user.empty())return ERROR_PATH_NOT_FOUND;
  if(!PlainLocalPath(user))return ERROR_CANT_ACCESS_FILE;
  if(!EnsureUserSettings(install,user))return ERROR_ACCESS_DENIED;
  Preferences value;value.display=ReadAppearance(user);value.schema=schema;
  value.pinyin=ReadPinyinSchemaPreference(user);value.double_schema=ReadDoubleSchemaPreference(user);
  value.learning=LearningEnabled(user);value.ordinary_fields=LearningInOrdinaryFields(user);value.shift_toggle=ShiftTogglesMode(user);
  if(schema){value.pinyin=schema;if(schema>=2)value.double_schema=schema;}
  return SavePreferences(user/L"settings.ini",value,true,LearningWrite::preserve)?ERROR_SUCCESS:ERROR_WRITE_FAULT;
}
#ifdef YANVY_PHRASE_PREVIEW
int PhrasePreview(HINSTANCE instance){
  auto root=ModuleDir()/L"preview-user-data";
  if(!std::filesystem::is_directory(root))return 2;
  auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(initialized))return 3;
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  PhraseDialog dialog{instance,nullptr};dialog.root=root;bool added=dialog.Show();CoUninitialize();return added?0:1;
}
#endif
int PreferencesUI(HINSTANCE instance,int show,const std::filesystem::path& preview_root,bool demonstration,bool exercise){
  auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(initialized))return 1;SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);INITCOMMONCONTROLSEX common{sizeof(common),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&common);
  // One settings window per user session. A second window would save stale
  // values over the first one's changes, so a repeat launch focuses it instead.
  HANDLE single=nullptr;
  if(preview_root.empty()){
    single=CreateMutexW(nullptr,TRUE,(L"Local\\YANVY.Settings."+UserSid()).c_str());
    if(single&&GetLastError()==ERROR_ALREADY_EXISTS){
      CloseHandle(single);
      for(int i=0;i<20;++i){
        if(HWND existing=FindWindowW(L"YANVY.Settings.rc1",nullptr)){
          if(IsIconic(existing))ShowWindow(existing,SW_RESTORE);
          SetForegroundWindow(existing);
          break;
        }
        Sleep(50); // The first instance may still be creating its window.
      }
      CoUninitialize();return 0;
    }
  }
  struct SingleGuard{HANDLE h;~SingleGuard(){if(h){ReleaseMutex(h);CloseHandle(h);}}} single_guard{single};
  if(preview_root.empty())MigrateLegacyUserData(UserDataRoot());
  View v;v.instance=instance;v.preview_root=preview_root;WNDCLASSW wc{};wc.hInstance=instance;wc.lpfnWndProc=Proc;wc.lpszClassName=L"YANVY.Settings.rc1";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));RegisterClassW(&wc);
  UINT dpi=FitSurfaceDpi(nullptr,GetDpiForSystem(),860,620);RECT rect{0,0,MulDiv(860,int(dpi),96),MulDiv(620,int(dpi),96)};DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;AdjustWindowRectExForDpi(&rect,style,FALSE,0,dpi);
  const auto title=preview_root.empty()?L"言舟 · 设置":L"言舟 · 设置（隔离词库）";
  auto window=CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,title,style,CW_USEDEFAULT,CW_USEDEFAULT,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,instance,&v);
  if(!window){CoUninitialize();return 1;}
  ImmAssociateContextEx(window,nullptr,IACE_CHILDREN);ImmAssociateContextEx(window,nullptr,0);
  ImmAssociateContextEx(v.phrase_search,nullptr,IACE_DEFAULT);
  ImmAssociateContextEx(v.edit_text,nullptr,IACE_DEFAULT);
  CenterSurface(window);
  if(demonstration&&!preview_root.empty()){
    SendMessageW(window,WM_COMMAND,NavLearning,0);
    SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
  }
  ShowWindow(window,show);
#ifdef YANVY_SETTINGS_PREVIEW_DATA
  if(exercise&&!preview_root.empty()){
    std::ofstream(preview_root/L"native-phrase-flow-progress.txt")<<"start\n";
    v.exercise_timer=SetTimer(nullptr,0,1100,nullptr);
  }
#else
  (void)exercise;
#endif
  MSG message;
  while(GetMessageW(&message,nullptr,0,0)>0){
#ifdef YANVY_SETTINGS_PREVIEW_DATA
    if(v.exercise_timer&&message.message==WM_TIMER&&!message.hwnd&&message.wParam==v.exercise_timer){
      v.ExercisePhraseFlow();continue;
    }
#endif
    if(message.message==WM_KEYDOWN){
      const bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
      const auto key=message.wParam;
      if(key==VK_TAB&&!ctrl&&!(GetKeyState(VK_MENU)&0x8000)&&(message.hwnd==window||IsChild(window,message.hwnd))){
        const HWND focus=GetFocus();
        const bool dropped=focus&&(SendMessageW(focus,CB_GETDROPPEDSTATE,0,0)||SendMessageW(GetParent(focus),CB_GETDROPPEDSTATE,0,0));
        if(!dropped&&v.MoveFocus((GetKeyState(VK_SHIFT)&0x8000)!=0))continue;
      }
      if(key>='1'&&key<='4'&&ctrl){SendMessageW(window,WM_COMMAND,NavInput+key-'1',0);continue;}
      if(v.page==2){
        if(ctrl&&key=='F'&&!v.editing){SetFocus(v.phrase_search);SendMessageW(v.phrase_search,EM_SETSEL,0,-1);continue;}
        if(ctrl&&key=='S'&&v.editing){v.SavePhrase();continue;}
        if(key==VK_ESCAPE&&v.expanded&&!v.saving_phrase&&
            !SendMessageW(v.edit_schema,CB_GETDROPPEDSTATE,0,0)){
          // Same rule as closing the window: unsaved edits need confirmation.
          if(v.DetailChanged()&&MessageBoxW(window,L"放弃尚未保存的词句修改？",L"言舟 · 设置",MB_OKCANCEL|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDOK)continue;
          v.CloseDetail(true);v.Sync();continue;
        }
        if(message.hwnd==v.phrase_list){
          int row=ListView_GetNextItem(v.phrase_list,-1,LVNI_FOCUSED);
          if(key==VK_RETURN||key==VK_SPACE){v.OpenDetail(row<0?0:row,true);continue;}
          if(v.detail_index>=0&&(key==VK_UP||key==VK_DOWN)){
            const int next=row+(key==VK_UP?-1:1);
            if(next>v.detail_index&&next<=v.detail_index+v.DetailRows){
              const int target=key==VK_UP?v.detail_index:v.detail_index+v.DetailRows+1;
              if(target<ListView_GetItemCount(v.phrase_list)){
                ListView_SetItemState(v.phrase_list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
                ListView_SetItemState(v.phrase_list,target,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
                ListView_EnsureVisible(v.phrase_list,target,FALSE);
              }
              continue;
            }
          }
        }
      }
      if(key=='S'&&ctrl&&IsWindowEnabled(v.save)&&v.page!=3){SendMessageW(window,WM_COMMAND,SaveButton,0);continue;}
    }
    if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
  }
  CoUninitialize();return 0;
}
#ifdef YANVY_PREFERENCES_FIXTURE
int PreferencesFixture(const std::filesystem::path& directory){
  if(std::filesystem::exists(directory)||!std::filesystem::create_directory(directory))return 1;
  const auto ini=directory/L"settings.ini";
  if(!WritePrivateProfileStringW(L"custom",L"synthetic",L"preserve-me",ini.c_str()))return 2;
  Preferences value;value.schema=value.pinyin=value.double_schema=4;value.display={32,2};
  if(!SavePreferences(ini,value)||ReadSchemaPreference(directory)!=4||ReadPinyinSchemaPreference(directory)!=4)return 3;
  auto display=ReadAppearance(directory);if(display.font_size!=32||display.theme!=2)return 4;
  if(ReadDoubleSchemaPreference(directory)!=4)return 4;
  if(!SavePreferences(ini,value,true))return 11;
  auto revision=ReadInputRevision(directory);
  if(revision.empty()||!SavePreferences(ini,value,true)||revision==ReadInputRevision(directory))return 12;
  revision=ReadInputRevision(directory);if(!SavePreferences(ini,value,false)||revision!=ReadInputRevision(directory))return 13;
  wchar_t custom[64]{};GetPrivateProfileStringW(L"custom",L"synthetic",L"",custom,64,ini.c_str());if(std::wstring(custom)!=L"preserve-me")return 5;
  for(auto file:std::filesystem::directory_iterator(directory))if(file.path().filename().wstring().find(L"pending-")!=std::wstring::npos)return 6;
  if(SavePreferences(directory/L"missing-parent"/L"settings.ini",value))return 7;
  if(ReadSchemaPreference(directory)!=4)return 8;
  WritePrivateProfileStringW(L"input",L"schema",L"99",ini.c_str());WritePrivateProfileStringW(L"input",L"pinyin_schema",L"999",ini.c_str());
  if(ReadSchemaPreference(directory)!=1||ReadPinyinSchemaPreference(directory)!=1)return 9;
  value.schema=0;value.pinyin=2;if(!SavePreferences(ini,value)||ReadSchemaPreference(directory)!=0||ReadPinyinSchemaPreference(directory)!=2)return 10;
  auto separate=directory/L"separate-user";
  if(ApplyInputScheme(directory,separate,3)!=0||ReadSchemaPreference(separate)!=3||ReadPinyinSchemaPreference(separate)!=3||ReadSchemaPreference(directory)!=0)return 14;
  wchar_t preserved[64]{};GetPrivateProfileStringW(L"custom",L"synthetic",L"",preserved,64,(separate/L"settings.ini").c_str());
  if(std::wstring(preserved)!=L"preserve-me")return 15;
  value.learning=true;if(!SavePreferences(ini,value)||!LearningEnabled(directory))return 16;
  auto learning_revision=LearningRevision(directory);if(learning_revision.empty())return 17;
  if(ApplyInputScheme(directory,directory,2)!=0||!LearningEnabled(directory))return 18;
  // The opt-in learning scope persists and survives the installer's scheme write.
  if(LearningInOrdinaryFields(directory))return 40;
  value.ordinary_fields=true;value.schema=2;value.pinyin=2;
  if(!SavePreferences(ini,value,false,LearningWrite::preserve)||!LearningInOrdinaryFields(directory)||
      ApplyInputScheme(directory,directory,2)!=0||!LearningInOrdinaryFields(directory))return 41;
  value.ordinary_fields=false;
  // Shift toggle: off by default, persists, and survives the scheme write.
  if(ShiftTogglesMode(directory))return 45;
  value.shift_toggle=true;
  if(!SavePreferences(ini,value,false,LearningWrite::preserve)||!ShiftTogglesMode(directory)||
      ApplyInputScheme(directory,directory,2)!=0||!ShiftTogglesMode(directory))return 46;
  value.shift_toggle=false;
  {
    // A profile reached through a junction resolves to its plain local target.
    const auto target=directory/L"junction-target",link=directory/L"junction-link";
    std::filesystem::create_directories(target/L"YANVY");
    wchar_t system[MAX_PATH]{};GetSystemDirectoryW(system,MAX_PATH);
    const auto command=L"\"\""+std::wstring(system)+L"\\cmd.exe\" /d /c mklink /J \""+link.wstring()+L"\" \""+target.wstring()+L"\" >nul\"";
    if(_wsystem(command.c_str())!=0||PlainLocalPath(link/L"YANVY"))return 42;
    const auto resolved=ResolveLocalPath(link/L"YANVY");
    if(resolved.empty()||!PlainLocalPath(resolved)||!std::filesystem::equivalent(resolved,target/L"YANVY"))return 43;
    const auto pending=ResolveLocalPath(link/L"YANVY"/L"not-created-yet");
    if(pending.empty()||pending.filename()!=L"not-created-yet")return 44;
    RemoveDirectoryW(link.c_str());
  }
  value.learning=false;if(!SavePreferences(ini,value,false,LearningWrite::only)||LearningEnabled(directory)||
      LearningRevision(directory)==learning_revision||ReadSchemaPreference(directory)!=2)return 19;
  value.learning=true;if(!SavePreferences(ini,value,true,LearningWrite::preserve)||LearningEnabled(directory))return 20;
  LocalLearning learning(directory);
  if(!learning.Remember(1,"huiyi",Utf8(L"会议纪要已整理"),true)||
      !learning.Remember(1,"shijian",Utf8(L"会议时间待确认"),true))return 21;
  auto rows=learning.ReadForManagement();
  auto old=rows.at(0),updated=old;
  updated.text=Utf8(L"纪要已核对");
  if(learning.Edit(old,rows.at(1))!=PhraseEditResult::duplicate||
      learning.Edit(old,updated)!=PhraseEditResult::saved)return 22;
  rows=LocalLearning(directory).ReadForManagement();
  if(rows.size()!=2||!SamePhrase(rows.at(0),updated)||rows.at(0).count!=old.count||
      rows.at(0).order!=old.order||rows.at(0).manual!=old.manual||
      learning.Edit(old,updated)!=PhraseEditResult::missing)return 23;
  HANDLE occupied=CreateFileW(learning.File().c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  if(occupied==INVALID_HANDLE_VALUE)return 24;
  auto retry=updated;retry.text=Utf8(L"纪要已复核");
  const auto failed=learning.Edit(updated,retry);
  CloseHandle(occupied);
  if(failed!=PhraseEditResult::unavailable||
      !SamePhrase(learning.ReadForManagement().at(0),updated)||
      learning.Edit(updated,retry)!=PhraseEditResult::saved||
      !SamePhrase(LocalLearning(directory).ReadForManagement().at(0),retry))return 25;
  return 0;
}
#endif
}
