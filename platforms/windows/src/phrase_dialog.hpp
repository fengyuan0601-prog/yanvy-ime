// SPDX-License-Identifier: BSD-3-Clause
// Private native data-entry dialog for the settings surface.
struct PhraseDialog {
  HINSTANCE instance;HWND owner,window=nullptr,code=nullptr,text=nullptr,scheme=nullptr;
  std::filesystem::path root;uint32_t initial=1;bool dark=false,added=false;UINT dpi=96;
  HFONT font=nullptr,caption=nullptr,heading=nullptr;HBRUSH brush=nullptr;
  std::wstring error=L"例如：编码 hytx → 收到，我会尽快处理。";
  int D(int v)const{return MulDiv(v,int(dpi),96);}
  RECT R(int l,int t,int r,int b)const{return {D(l),D(t),D(r),D(b)};}
  static LRESULT CALLBACK Proc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    auto self=reinterpret_cast<PhraseDialog*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE){self=static_cast<PhraseDialog*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);self->window=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
    if(!self)return DefWindowProcW(window,message,wp,lp);
    const auto p=Palette::Get(self->dark);
    if(message==WM_CREATE){
      auto control=[&](const wchar_t* cls,const wchar_t* label,DWORD style,int id,RECT r){auto c=CreateWindowExW(wcscmp(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,r.left,r.top,r.right-r.left,r.bottom-r.top,window,reinterpret_cast<HMENU>(INT_PTR(id)),self->instance,nullptr);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(self->font),TRUE);return c;};
      self->scheme=control(L"COMBOBOX",L"输入方案",CBS_DROPDOWNLIST,31,self->R(120,80,456,280));
      for(auto name:ime::kSchemaLabels)SendMessageW(self->scheme,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
      SendMessageW(self->scheme,CB_SETCURSEL,self->initial,0);
      self->code=control(L"EDIT",L"",ES_AUTOHSCROLL,32,self->R(120,133,456,156));ImmAssociateContextEx(self->code,nullptr,0);SendMessageW(self->code,EM_SETLIMITTEXT,160,0);
      self->text=control(L"EDIT",L"",ES_AUTOHSCROLL,33,self->R(120,183,456,206));SendMessageW(self->text,EM_SETLIMITTEXT,80,0);
      SetWindowTextW(self->code,L"");SetWindowTextW(self->text,L"");
      auto cancel=control(L"BUTTON",L"取消",BS_OWNERDRAW,IDCANCEL,self->R(232,288,336,328));TrackSurface(cancel);
      auto save=control(L"BUTTON",L"添加短语",BS_OWNERDRAW,IDOK,self->R(348,288,456,328));TrackSurface(save);SetFocus(self->code);return 0;
    }
    if(message==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(window,&ps);RECT r{};GetClientRect(window,&r);Fill(dc,r,Canvas(self->dark));Label(dc,L"把常用的一句，留在本机",self->R(24,20,456,60),self->heading,p.text);
      Label(dc,L"输入方案",self->R(24,80,112,112),self->font,p.text);Label(dc,L"触发编码",self->R(24,128,112,160),self->font,p.text);Label(dc,L"常用词句",self->R(24,176,112,212),self->font,p.text);
      Label(dc,self->error.c_str(),self->R(24,232,456,272),self->caption,p.muted);EndPaint(window,&ps);return 0;}
    if(message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT){auto dc=reinterpret_cast<HDC>(wp);SetTextColor(dc,p.text);SetBkColor(dc,p.background);return reinterpret_cast<LRESULT>(self->brush);}
    if(message==WM_DRAWITEM){auto item=reinterpret_cast<DRAWITEMSTRUCT*>(lp);wchar_t label[64]{};GetWindowTextW(item->hwndItem,label,64);SurfaceButton(item->hDC,item->rcItem,label,self->font,self->D(8),p,item->CtlID==IDOK,false,item->itemState&ODS_SELECTED,SurfaceHot(item->hwndItem),item->itemState&ODS_FOCUS);return TRUE;}
    if(message==WM_COMMAND){
      if(LOWORD(wp)==IDCANCEL){DestroyWindow(window);return 0;}
      if(LOWORD(wp)==IDOK){
        wchar_t code[161]{},text[81]{};GetWindowTextW(self->code,code,161);GetWindowTextW(self->text,text,81);CharLowerBuffW(code,DWORD(wcslen(code)));
        auto schema=SendMessageW(self->scheme,CB_GETCURSEL,0,0);
        if(schema==0&&(wcslen(code)>4||std::wstring(code).find_first_not_of(L"abcdefghijklmnopqrstuvwxyz")!=std::wstring::npos)){
          self->error=L"五笔 86 的触发编码需要 1–4 个字母。";InvalidateRect(window,nullptr,TRUE);return 0;
        }
        if(schema<0||!LocalLearning::Code(Utf8(code))||!LocalLearning::Text(Utf8(text),true)){self->error=L"请输入 a–z、分号或单引号编码，以及 1–80 字的词句。";InvalidateRect(window,nullptr,TRUE);return 0;}
        LocalLearning learning(self->root);
        if(!learning.Remember(uint32_t(schema),Utf8(code),Utf8(text),true)){self->error=L"未能保存，请检查本地目录权限或已有数据。";InvalidateRect(window,nullptr,TRUE);return 0;}
        self->added=true;DestroyWindow(window);return 0;
      }
    }
    if(message==WM_CLOSE){DestroyWindow(window);return 0;}return DefWindowProcW(window,message,wp,lp);
  }
  bool Show(){
    dpi=owner?GetDpiForWindow(owner):GetDpiForSystem();font=Font(D(14));caption=Font(D(12));heading=Font(D(20),FW_SEMIBOLD);brush=CreateSolidBrush(Palette::Get(dark).background);
    WNDCLASSW wc{};wc.lpfnWndProc=Proc;wc.hInstance=instance;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));wc.lpszClassName=L"YANVY.PhraseDialog";RegisterClassW(&wc);
    RECT r=R(0,0,480,352);DWORD style=WS_CAPTION|WS_SYSMENU;AdjustWindowRectExForDpi(&r,style,FALSE,WS_EX_CONTROLPARENT,dpi);
    window=CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,L"添加常用词句",style,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,owner,nullptr,instance,this);
    if(window){BOOL value=dark;DwmSetWindowAttribute(window,20,&value,sizeof(value));CenterSurface(window);EnableWindow(owner,FALSE);ShowWindow(window,SW_SHOW);SetFocus(code);
      MSG msg;while(IsWindow(window)&&GetMessageW(&msg,nullptr,0,0)>0){
        if(msg.message==WM_KEYDOWN&&msg.wParam==VK_RETURN&&!SendMessageW(scheme,CB_GETDROPPEDSTATE,0,0))SendMessageW(window,WM_COMMAND,IDOK,0);
        else if(msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE)SendMessageW(window,WM_COMMAND,IDCANCEL,0);
        else if(!IsDialogMessageW(window,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
      }EnableWindow(owner,TRUE);SetForegroundWindow(owner);
    }
    DeleteObject(font);DeleteObject(caption);DeleteObject(heading);DeleteObject(brush);return added;
  }
};
