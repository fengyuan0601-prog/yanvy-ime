// SPDX-License-Identifier: BSD-3-Clause
// Synthetic-input acceptance host using an ordinary native RichEdit control.
// Its self-test drives the fixture TIP with the real RichEdit TSF context.
// It never sends input to another application. Reports use only fixed samples.
#include <windows.h>
#include <shellapi.h>
#include <richedit.h>
#include <ole2.h>
#include <msctf.h>
#include <inputscope.h>
#include <wrl/client.h>
#include "ids.hpp"
#include "msctf_compat.hpp"
#include "text_host_fixture.hpp"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
using Microsoft::WRL::ComPtr;
constexpr int save_id=101;
constexpr UINT self_test_message=WM_APP+1;
constexpr wchar_t expected[]=L"你好abc中国";
HWND editor=nullptr,status=nullptr,save=nullptr,instructions=nullptr,diagnostics=nullptr;
HFONT font=nullptr;
std::filesystem::path output;
bool require_edited_phrase=false,declared_scope=false;
template<class Function>Function ResolveExport(HMODULE module,const char* name) {
  auto symbol=GetProcAddress(module,name);Function function=nullptr;
  static_assert(sizeof(function)==sizeof(symbol));std::memcpy(&function,&symbol,sizeof(function));return function;
}
class LocalTip {
 public:
  HRESULT Mode(bool& open) const {
    ComPtr<ITfCompartmentMgr> compartments;
    ComPtr<ITfCompartment> mode;
    HRESULT hr = manager_.As(&compartments);
    if (SUCCEEDED(hr)) hr = compartments->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &mode);
    VARIANT current;
    VariantInit(&current);
    if (SUCCEEDED(hr)) hr = mode->GetValue(&current);
    if (SUCCEEDED(hr)) {
      if (current.vt == VT_I4) open = current.lVal != 0;
      else if (current.vt == VT_EMPTY) open = true; // TIP's initial default
      else hr = E_FAIL;
    }
    VariantClear(&current);
    return hr;
  }
  yanvy::TextHostDiagnostics Counts() const {
    using Snapshot = HRESULT(WINAPI*)(yanvy::TextHostDiagnostics*,DWORD);
    yanvy::TextHostDiagnostics counts{};
    if (auto get = ResolveExport<Snapshot>(module_,"YanvyGetTextHostDiagnostics")) get(&counts,sizeof(counts));
    return counts;
  }
  bool Stroke(UINT vk, bool ctrl=false, bool shift=false) const {
    using GetKeySink = HRESULT(WINAPI*)(ITfKeyEventSink**);
    auto get_key_sink = ResolveExport<GetKeySink>(module_, "YanvyGetTextHostKeySink");
    ComPtr<ITfKeyEventSink> keys;
    ComPtr<ITfDocumentMgr> document;
    ComPtr<ITfContext> context;
    if (!get_key_sink || FAILED(get_key_sink(&keys)) ||
        FAILED(manager_->GetFocus(&document)) || !document ||
        FAILED(document->GetTop(&context)) || !context) return false;
    struct Keyboard {
      BYTE saved[256]{};
      bool valid = GetKeyboardState(saved) != FALSE;
      ~Keyboard() { if (valid) SetKeyboardState(saved); }
    } keyboard;
    if (!keyboard.valid) return false;
    BYTE state[256]{};
    if (ctrl) state[VK_CONTROL] = state[VK_LCONTROL] = 0x80;
    if (shift) state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
    state[vk] = 0x80;
    if (!SetKeyboardState(state)) return false;
    const auto scan = LPARAM(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16;
    // Dispatch exactly once after testing. If TSF leaves a printable key for
    // the host, insert it only into this fixture's own focused RichEdit.
    BOOL interested=FALSE, eaten=FALSE;
    if (FAILED(keys->OnTestKeyDown(context.Get(), vk, scan|1, &interested)) ||
        (interested && FAILED(keys->OnKeyDown(context.Get(), vk, scan|1, &eaten)))) return false;
    if (!eaten && !ctrl && vk >= 'A' && vk <= 'Z' && GetFocus() == editor)
      SendMessageW(editor, WM_CHAR, wchar_t(vk - 'A' + 'a'), scan|1);
    // A shifted number-row symbol the TIP leaves to the host (@ # % & *).
    if (!eaten && !ctrl && shift && vk >= '0' && vk <= '9' && GetFocus() == editor) {
      WCHAR typed[4]{};
      // Queue it, as TranslateMessage does: the character must follow any
      // document write RichEdit deferred during the key dispatch.
      if (ToUnicodeEx(vk, UINT(scan >> 16), state, typed, 4, 4, GetKeyboardLayout(0)) == 1)
        PostMessageW(editor, WM_CHAR, typed[0], scan|1);
    }
    state[vk] = 0;
    SetKeyboardState(state);
    BOOL released = FALSE;
    keys->OnKeyUp(context.Get(), vk, scan|1|(LPARAM(1)<<30)|(LPARAM(1)<<31), &released);
    return eaten != FALSE;
  }
  // A bare Shift press and release, delivered the way TSF tests and sends it.
  bool ShiftTap() const {
    using GetKeySink = HRESULT(WINAPI*)(ITfKeyEventSink**);
    auto get_key_sink = ResolveExport<GetKeySink>(module_, "YanvyGetTextHostKeySink");
    ComPtr<ITfKeyEventSink> keys;ComPtr<ITfDocumentMgr> document;ComPtr<ITfContext> context;
    if (!get_key_sink || FAILED(get_key_sink(&keys)) || FAILED(manager_->GetFocus(&document)) || !document ||
        FAILED(document->GetTop(&context)) || !context) return false;
    struct Keyboard { BYTE saved[256]{}; bool valid=GetKeyboardState(saved)!=FALSE; ~Keyboard(){ if(valid)SetKeyboardState(saved); } } keyboard;
    if (!keyboard.valid) return false;
    BYTE state[256]{};state[VK_SHIFT]=state[VK_LSHIFT]=0x80;
    if (!SetKeyboardState(state)) return false;
    const auto scan = LPARAM(MapVirtualKeyW(VK_SHIFT, MAPVK_VK_TO_VSC)) << 16;
    BOOL interested=FALSE,eaten=FALSE;
    if (FAILED(keys->OnTestKeyDown(context.Get(), VK_SHIFT, scan|1, &interested))) return false;
    if (interested && FAILED(keys->OnKeyDown(context.Get(), VK_SHIFT, scan|1, &eaten))) return false;
    state[VK_SHIFT]=state[VK_LSHIFT]=0;SetKeyboardState(state);
    const LPARAM up=scan|1|(LPARAM(1)<<30)|(LPARAM(1)<<31);
    if (FAILED(keys->OnTestKeyUp(context.Get(), VK_SHIFT, up, &interested))) return false;
    if (interested && FAILED(keys->OnKeyUp(context.Get(), VK_SHIFT, up, &eaten))) return false;
    return true;
  }
  std::wstring Describe() const {
    if(!module_||!manager_||!profiles_)return L"系统安装模式；未配置本地测试 DLL。";
    using Snapshot=HRESULT(WINAPI*)(yanvy::TextHostDiagnostics*,DWORD);
    auto snapshot=ResolveExport<Snapshot>(module_,"YanvyGetTextHostDiagnostics");
    yanvy::TextHostDiagnostics values;
    if(!snapshot||FAILED(snapshot(&values,sizeof(values))))return L"此测试 DLL 不提供只读状态。";
    ComPtr<ITfCompartmentMgr> compartments;ComPtr<ITfCompartment> mode;
    VARIANT current;VariantInit(&current);
    const wchar_t* input=L"未知";
    if(SUCCEEDED(manager_.As(&compartments))&&SUCCEEDED(compartments->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE,&mode))&&
        SUCCEEDED(mode->GetValue(&current))&&current.vt==VT_I4)input=current.lVal?L"中文":L"英文";
    VariantClear(&current);
    TF_INPUTPROCESSORPROFILE active{};
    const bool selected=profiles_->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD,&active)==S_OK&&active.clsid==clsid_&&active.guidProfile==profile_;
    wchar_t line[384]{};
    swprintf(line,std::size(line),L"只读状态：%ls；profile=%ls；TIP 激活/释放=%ld/%ld\nTest=%ld Down=%ld Preserved=%ld Cancel=%ld 线程失焦=%ld\n文档焦点=%ld 选择取消=%ld 引擎Focus=%ld（不含键值或文本）",
        input,selected?L"本地测试":L"其他/无键盘分类",values.activations,values.deactivations,values.test_down,values.key_down,values.preserved,
        values.cancellations,values.thread_blur,values.document_focus,values.selection_cancel,values.broker_focus);
    return line;
  }
  HRESULT Start(const std::filesystem::path& dll,const std::wstring& suffix,const std::filesystem::path& user_root) {
    if(!dll.is_absolute()||!user_root.is_absolute())return E_INVALIDARG;
    module_=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!module_)return HRESULT_FROM_WIN32(GetLastError());
    using Configure=HRESULT(WINAPI*)(const wchar_t*,const wchar_t*);
    auto configure=ResolveExport<Configure>(module_,"YanvyConfigureTextHost");
    // Refuse a distributable DLL: it cannot isolate the broker or preferences.
    if(!configure)return E_NOINTERFACE;
    HRESULT hr=configure(suffix.c_str(),user_root.c_str());if(FAILED(hr))return hr;
    hr=CoCreateInstance(CLSID_TF_ThreadMgr,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&manager_));if(FAILED(hr))return hr;
    hr=manager_->Activate(&client_);if(FAILED(hr))return hr;
    active_=true;
    hr=CoCreateInstance(CLSID_TF_InputProcessorProfiles,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&profiles_));if(FAILED(hr))return hr;
    restore_=profiles_->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD,&previous_)==S_OK;
    using GetFactory=HRESULT(WINAPI*)(REFCLSID,REFIID,void**);
    auto get_factory=ResolveExport<GetFactory>(module_,"DllGetClassObject");
    if(!get_factory)return E_NOINTERFACE;
    hr=get_factory(yanvy::kService,IID_PPV_ARGS(&factory_));if(FAILED(hr))return hr;
    hr=CoCreateGuid(&clsid_);if(FAILED(hr))return hr;
    hr=CoCreateGuid(&profile_);if(FAILED(hr))return hr;
    hr=CoRegisterClassObject(clsid_,factory_.Get(),CLSCTX_INPROC_SERVER,REGCLS_MULTIPLEUSE,&registration_);if(FAILED(hr))return hr;
    language_=LOWORD(GetKeyboardLayout(0));
    const wchar_t name[]=L"YANVY isolated RichEdit acceptance";
    // Values from WinSDK msctf.h: LOCALPROCESS=4, HIDDENINSETTINGUI=2.
    hr=profiles_->RegisterProfile(clsid_,language_,profile_,name,UINT(std::size(name)-1),L"",0,0,nullptr,0,TRUE,6);
    if(FAILED(hr))return hr;
    registered_=true;
    // Zero flags confines activation to this calling thread and never updates
    // the user's registry or the desktop/session input method selection.
    hr=profiles_->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR,language_,clsid_,profile_,nullptr,0);
    return hr==S_OK?S_OK:FAILED(hr)?hr:E_FAIL;
  }
  ~LocalTip() {
    if(registered_){
      profiles_->DeactivateProfile(TF_PROFILETYPE_INPUTPROCESSOR,language_,clsid_,profile_,nullptr,0);
      profiles_->UnregisterProfile(clsid_,language_,profile_,4);
    }
    if(restore_)profiles_->ActivateProfile(previous_.dwProfileType,previous_.langid,previous_.clsid,previous_.guidProfile,previous_.hkl,0);
    if(registration_)CoRevokeClassObject(registration_);
    factory_.Reset();profiles_.Reset();
    if(active_)manager_->Deactivate();
    manager_.Reset();
    // Keep the module mapped until process exit: TSF/RichEdit may retain a COM
    // reference after unregistration. Never unload code out from under it.
  }
 private:
  HMODULE module_=nullptr;bool active_=false,registered_=false,restore_=false;
  DWORD registration_=0;GUID clsid_{},profile_{};LANGID language_=0;TfClientId client_=TF_CLIENTID_NULL;
  TF_INPUTPROCESSORPROFILE previous_{};
  ComPtr<ITfThreadMgr> manager_;ComPtr<ITfInputProcessorProfileMgr> profiles_;ComPtr<IClassFactory> factory_;
};
LocalTip* local_state=nullptr;
bool self_test=false;
int self_test_result=6;
int scope_test=0;  // 0 = daily sequence; 1 = ordinary-field learning on; -1 = off
std::filesystem::path test_user_root;  // Isolated settings folder given on the command line.

std::wstring EditorText() {
  wchar_t text[257]{};
  GetWindowTextW(editor, text, int(std::size(text)));
  return text;
}

void CheckDailyInput(HWND window) {
  std::ofstream report(output);
  if (!report) { PostQuitMessage(6); return; }
  auto check = [&](bool pass, const char* name) {
    report << (pass ? "PASS " : "FAIL ") << name << "\n";
    if(!pass){
      // Synthetic test text only: record the editor contents for diagnosis.
      const auto actual=EditorText();
      std::string bytes(actual.size()*4,'\0');
      bytes.resize(WideCharToMultiByte(CP_UTF8,0,actual.c_str(),int(actual.size()),bytes.data(),int(bytes.size()),nullptr,nullptr));
      report << "     editor=" << bytes << "\n";
    }
    report.flush();
    return pass;
  };
  const auto pump = [] {
    // RichEdit can defer a write session until its key dispatch returns.
    // Give its own queue the same chance to finish as during normal typing.
    MSG message{};
    for (int i=0; i<128 && PeekMessageW(&message,nullptr,0,0,PM_REMOVE); ++i) {
      if (message.message == WM_QUIT) { PostQuitMessage(int(message.wParam)); return; }
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
  };
  auto stroke = [&](UINT key, bool ctrl=false, bool shift=false) {
    const bool handled = local_state->Stroke(key,ctrl,shift);
    pump();
    // Exercise the ordinary edit-session idle boundary between key strokes.
    Sleep(25);
    pump();
    return handled;
  };
  auto text = [&](std::wstring_view keys) { for (auto key : keys) stroke(UINT(key)); };
  bool open=false;
  const bool focus = GetFocus() == editor;
  bool ok = check(focus, "native RichEdit focused");
  if (scope_test != 0) {
    // RichEdit here declares no input type, like most Win32, Office and
    // browser fields. Seeded data: manual nihao=会议纪要已整理,
    // automatic shijian=会议时间待确认.
    const bool everywhere = scope_test > 0;
    // Let the TIP finish connecting to the isolated broker before typing.
    for (int i=0; i<200 && !local_state->Counts().document_focus; ++i) { Sleep(25); pump(); }
    ok &= check(local_state->Counts().document_focus > 0, "TSF document focus reached the TIP");
    if (focus) {
      if (SUCCEEDED(local_state->Mode(open)) && !open) stroke(VK_SPACE,true);
      ok &= check(SUCCEEDED(local_state->Mode(open)) && open, "Chinese mode selected through real TSF");
      text(L"SHIJIAN");
      ok &= check(stroke(VK_SPACE), "space commits in an undeclared field");
      const auto learned = EditorText();
      ok &= check(everywhere ? learned==L"会议时间待确认" : (!learned.empty() && learned!=L"会议时间待确认"),
                  everywhere ? "ordinary-field switch on: automatic phrase offered in undeclared field"
                             : "ordinary-field switch off: automatic phrase withheld in undeclared field");
      auto narrow = [](const std::wstring& w) {
        std::string s(w.size()*4,'\0');
        s.resize(WideCharToMultiByte(CP_UTF8,0,w.c_str(),int(w.size()),s.data(),int(s.size()),nullptr,nullptr));
        return s;
      };
      report << "INFO synthetic commit=" << narrow(learned) << '\n';
      ok &= check(local_state->Counts().scope_unavailable > 0, "field reported no declared input type");
      text(L"NIHAO");
      ok &= check(stroke(VK_OEM_COMMA) && EditorText()==learned+L"会议纪要已整理，",
                  "comma commits the highlighted manual phrase plus Chinese comma");
      report << "INFO synthetic text=" << narrow(EditorText()) << '\n';
    }
    report << (ok ? "RESULT PASS" : "RESULT FAIL") << '\n';
    self_test_result = ok ? 0 : 6;
    SetWindowTextW(window,L"YANVY 原生输入验收结果 · 合成文本专用");
    return;
  }
  if(require_edited_phrase)ok &= check(declared_scope,"explicit text scope applied to RichEdit");
  if (focus) {
    if (SUCCEEDED(local_state->Mode(open)) && !open) stroke(VK_SPACE,true);
    ok &= check(SUCCEEDED(local_state->Mode(open)) && open, "Chinese mode selected through real TSF");
    text(L"NIHAO");
    const bool chose_first = stroke(VK_SPACE);
    const auto first = EditorText();
    const auto counts = local_state->Counts();
    // Seeded data: manual nihao=会议纪要已整理. A field with no declared type
    // still shows manual phrases (never automatic ones); restricted or
    // deferred fields get only the built-in phrase.
    const bool fallback = counts.scope_unavailable || counts.scope_restricted || counts.scope_deferred;
    const bool manual_allowed = counts.scope_unavailable && !counts.scope_restricted && !counts.scope_deferred;
    ok &= check(chose_first && (require_edited_phrase ? first==L"您好" :
                    fallback ? first==(manual_allowed ? L"会议纪要已整理" : L"你好")
                             : counts.scope_ordinary && first==L"您好"),
                require_edited_phrase ? "edited personal phrase commits in RichEdit" :
                fallback ? "unknown scope offers manual phrases only (automatic phrases withheld)"
                         : "verified scope commits the stored personal phrase");
    stroke(VK_SPACE,true);
    ok &= check(SUCCEEDED(local_state->Mode(open)) && !open, "Ctrl+Space selects English");
    text(L"ABC");
    ok &= check(EditorText()==first+L"abc", "English letters reach RichEdit as typed");
    stroke(VK_SPACE,true);
    ok &= check(SUCCEEDED(local_state->Mode(open)) && open, "Ctrl+Space returns to Chinese");
    text(L"ZHONGGUO");
    ok &= check(stroke(VK_SPACE) && EditorText()==first+L"abc中国", "Chinese input resumes in the same field");
    text(L"WOJINTIANYOUKONX");
    const bool backspace = stroke(VK_BACK);
    text(L"G");
    ok &= check(backspace && stroke(VK_SPACE) &&
                EditorText()==first+L"abc中国我今天有空", "long sentence survives a correction before commit");
    text(L"NIHAO");
    ok &= check(stroke(VK_ESCAPE) && EditorText()==first+L"abc中国我今天有空",
                "Escape discards only unfinished text");
    ok &= check(stroke('1',false,true) && EditorText()==first+L"abc中国我今天有空！",
                "shifted number-row exclamation uses Chinese punctuation");
    const auto sentence=first+L"abc中国我今天有空！";
    text(L"NIHAO");
    stroke('2',false,true);
    ok &= check(EditorText()==sentence+first+L"@", "@ during a code commits the candidate, then types @");
    stroke('2',false,true);
    ok &= check(EditorText()==sentence+first+L"@@", "@ with no code goes to the application");
    const bool shift_enabled=!test_user_root.empty()&&
        GetPrivateProfileIntW(L"input",L"shift_toggle",0,(test_user_root/L"settings.ini").c_str())==1;
    if(shift_enabled){
      text(L"NIHAO");
      local_state->ShiftTap();pump();
      ok &= check(SUCCEEDED(local_state->Mode(open)) && !open && EditorText()==sentence+first+L"@@nihao",
                  "Shift tap commits the code as letters and selects English");
      local_state->ShiftTap();pump();
      ok &= check(SUCCEEDED(local_state->Mode(open)) && open, "a second Shift tap returns to Chinese");
    }else{
      local_state->ShiftTap();pump();
      ok &= check(SUCCEEDED(local_state->Mode(open)) && open, "Shift tap keeps the mode when the option is off");
    }
  }
  self_test_result = ok ? 0 : 6;
  if(require_edited_phrase)report<<(ok?"RESULT PASS":"RESULT FAIL")<<'\n';
  SetWindowTextW(status, ok ? L"已通过合成输入验证。" : L"合成输入验证有失败项。");
  // Keep this running window available for an up-to-date inspection.
  SetWindowTextW(window,L"YANVY 原生输入验收结果 · 合成文本专用");
}

void Layout(HWND window) {
  RECT r{};GetClientRect(window,&r);
  const int width=(r.right>40?r.right-40:0);
  MoveWindow(instructions,20,16,width,88,TRUE);
  MoveWindow(editor,20,108,width,(r.bottom>278?r.bottom-278:0),TRUE);
  MoveWindow(save,20,r.bottom-155,250,36,TRUE);
  MoveWindow(diagnostics,20,r.bottom-111,width,86,TRUE);
  MoveWindow(status,20,r.bottom-32,width,30,TRUE);
}
void SaveResult() {
  const int length=GetWindowTextLengthW(editor);
  // The length bound also ensures accidentally pasted private text is not read.
  if(length!=int(std::size(expected)-1)) {
    SetWindowTextW(status,L"未通过：请只输入上方固定的合成测试文本。没有保存输入内容。");return;
  }
  wchar_t value[std::size(expected)]{};
  GetWindowTextW(editor,value,int(std::size(value)));
  if(std::wstring(value)!=expected) {
    SecureZeroMemory(value,sizeof(value));
    SetWindowTextW(status,L"未通过：文本与合成样例不同。没有保存输入内容。");return;
  }
  SecureZeroMemory(value,sizeof(value));
  HANDLE file=CreateFileW(output.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(file==INVALID_HANDLE_VALUE) {
    SetWindowTextW(status,L"无法保存：输出文件必须尚不存在，且目录可写。");return;
  }
#ifdef _WIN64
  constexpr char report[]="{\"passed\":true,\"host\":\"native-rich-edit\",\"architecture\":\"x64\",\"text\":\"\u4f60\u597dabc\u4e2d\u56fd\"}\n";
#else
  constexpr char report[]="{\"passed\":true,\"host\":\"native-rich-edit\",\"architecture\":\"x86\",\"text\":\"\u4f60\u597dabc\u4e2d\u56fd\"}\n";
#endif
  DWORD written=0;
  const bool ok=WriteFile(file,report,DWORD(sizeof(report)-1),&written,nullptr)&&written==sizeof(report)-1;
  CloseHandle(file);
  SetWindowTextW(status,ok?L"通过：已保存固定合成测试结果。":L"保存失败；请使用新的输出文件重试。");
}
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM wp,LPARAM lp) {
  switch(message) {
    case WM_CREATE: {
      auto instance=reinterpret_cast<CREATESTRUCTW*>(lp)->hInstance;
      instructions=CreateWindowW(L"STATIC",L"合成测试专用，请勿输入个人内容。\n用实际键盘输入：你好 → Ctrl+空格 → abc → Ctrl+空格 → 中国\n最终文本：你好abc中国；点击下方按钮仅保存此固定样例。",
          WS_CHILD|WS_VISIBLE,0,0,0,0,window,nullptr,instance,nullptr);
      editor=CreateWindowExW(WS_EX_CLIENTEDGE,MSFTEDIT_CLASS,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,
          0,0,0,0,window,nullptr,instance,nullptr);
      save=CreateWindowW(L"BUTTON",L"验证并保存合成测试结果",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,
          0,0,0,0,window,reinterpret_cast<HMENU>(save_id),instance,nullptr);
      status=CreateWindowW(L"STATIC",L"尚未保存。此工具不能证明按键来源或全部应用兼容。",WS_CHILD|WS_VISIBLE,0,0,0,0,window,nullptr,instance,nullptr);
      diagnostics=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE,0,0,0,0,window,nullptr,instance,nullptr);
      if(!instructions||!editor||!save||!status||!diagnostics)return -1;
      font=CreateFontW(-20,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,L"Segoe UI");
      for(auto child:{instructions,editor,save,status,diagnostics})SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
      SendMessageW(editor,EM_SETTEXTMODE,TM_PLAINTEXT,0);
      // Enable the standard RichEdit TSF integration, without an IME API shim.
      SendMessageW(editor,EM_SETEDITSTYLE,SES_USECTF,SES_USECTF);
      if(require_edited_phrase){
        using SetScope=HRESULT(WINAPI*)(HWND,InputScope);
        auto set_scope=ResolveExport<SetScope>(GetModuleHandleW(L"msctf.dll"),"SetInputScope");
        declared_scope=set_scope&&SUCCEEDED(set_scope(editor,IS_TEXT));
      }
      SendMessageW(editor,EM_EXLIMITTEXT,0,256);
      SetTimer(window,1,500,nullptr);
      return 0;
    }
    case WM_SIZE: Layout(window);return 0;
    case WM_SETFOCUS: if(editor)SetFocus(editor);return 0;
    case WM_TIMER: if(local_state)SetWindowTextW(diagnostics,local_state->Describe().c_str());return 0;
    case WM_COMMAND: if(LOWORD(wp)==save_id&&HIWORD(wp)==BN_CLICKED){SaveResult();return 0;}break;
    case self_test_message: CheckDailyInput(window);return 0;
    case WM_DESTROY: PostQuitMessage(self_test ? self_test_result : 0);return 0;
  }
  return DefWindowProcW(window,message,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
  int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);
  if(!args)return 1;
  std::filesystem::path local_tip,user_root;std::wstring name_space;bool valid=true;
  for(int i=1;i<count;i+=2){
    if(i+1==count){valid=false;break;}
    const std::wstring flag=args[i];
    if(flag==L"--output"&&output.empty())output=args[i+1];
    else if(flag==L"--local-tip"&&local_tip.empty())local_tip=args[i+1];
    else if(flag==L"--namespace"&&name_space.empty())name_space=args[i+1];
    else if(flag==L"--user-root"&&user_root.empty())user_root=args[i+1];
    else if(flag==L"--self-test"&&std::wstring(args[i+1])==L"1")self_test=true;
    else if(flag==L"--edited-phrase"&&std::wstring(args[i+1])==L"1")require_edited_phrase=true;
    else if(flag==L"--scope-learning"&&!scope_test&&(std::wstring(args[i+1])==L"on"||std::wstring(args[i+1])==L"off"))
      scope_test=std::wstring(args[i+1])==L"on"?1:-1;
    else {valid=false;break;}
  }
  LocalFree(args);
  if(!valid||!output.is_absolute()||output.lexically_normal()!=output||output.filename().empty())return 2;
  if(local_tip.empty()!=user_root.empty()||local_tip.empty()!=name_space.empty())return 2;
  if(self_test&&(local_tip.empty()||std::filesystem::exists(output)))return 2;
  if((require_edited_phrase||scope_test)&&!self_test)return 2;
  if(require_edited_phrase&&scope_test)return 2;
  if(FAILED(OleInitialize(nullptr)))return 3;
  int result=5;
  {
  LocalTip tip;
  local_state=&tip;
  if(!local_tip.empty()){
    test_user_root=user_root;
    const HRESULT hr=tip.Start(local_tip,name_space,user_root);
    if(FAILED(hr)){
      wchar_t error[160]{};swprintf(error,std::size(error),L"进程本地输入法初始化失败：0x%08lX。未进行系统安装。",static_cast<unsigned long>(hr));
      MessageBoxW(nullptr,error,L"YANVY 合成验收工具",MB_OK|MB_ICONERROR);
      result=6;
    }else result=0;
  }else result=0;
  if(!result){
  HMODULE rich=LoadLibraryW(L"Msftedit.dll");
  if(!rich)result=4;
  else{
  WNDCLASSW klass{};klass.lpfnWndProc=WindowProc;klass.hInstance=instance;
  klass.lpszClassName=L"YANVY-Synthetic-Text-Host";klass.hCursor=LoadCursorW(nullptr,IDC_IBEAM);
  klass.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
  RegisterClassW(&klass);
#ifdef _WIN64
  const wchar_t title[]=L"YANVY 原生输入验收 · x64 · 合成文本专用";
#else
  const wchar_t title[]=L"YANVY 原生输入验收 · x86 · 合成文本专用";
#endif
  HWND window=CreateWindowW(klass.lpszClassName,title,WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,860,580,nullptr,nullptr,instance,nullptr);
  result=5;
  if(window) {
    ShowWindow(window,show);UpdateWindow(window);
    if(require_edited_phrase||scope_test)SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
    SetFocus(editor);
    if(self_test)PostMessageW(window,self_test_message,0,0);
    MSG message{};
    while((result=int(GetMessageW(&message,nullptr,0,0)))>0){TranslateMessage(&message);DispatchMessageW(&message);}
    if(result==0)result=int(message.wParam);
  }
  if(font)DeleteObject(font);
  FreeLibrary(rich);
  }
  local_state=nullptr;
  }
  }
  OleUninitialize();return result;
}
