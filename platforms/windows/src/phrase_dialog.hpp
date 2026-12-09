// SPDX-License-Identifier: BSD-3-Clause
// Private native data-entry dialog for the settings surface. Its fields share
// the settings page style: borderless edits inside painted rounded frames and
// an owner-drawn scheme list.
struct PhraseDialog {
  HINSTANCE instance;HWND owner,window=nullptr,code=nullptr,text=nullptr,scheme=nullptr,cancel=nullptr,save=nullptr;
  std::filesystem::path root;uint32_t initial=1;bool dark=false,added=false,failed=false;UINT dpi=96;
  HFONT font=nullptr,caption=nullptr,heading=nullptr;HBRUSH brush=nullptr;
  std::wstring error=L"例如：编码 hytx → 收到，我会尽快处理。";
  int D(int v)const{return MulDiv(v,int(dpi),96);}
  RECT R(int l,int t,int r,int b)const{return {D(l),D(t),D(r),D(b)};}
  // Frames around the borderless edits (painted by the dialog).
  RECT CodeFrame()const{return R(120,128,456,160);}
  RECT TextFrame()const{return R(120,176,456,208);}
  void Fail(const wchar_t* message){error=message;failed=true;InvalidateRect(window,nullptr,FALSE);}
  static LRESULT CALLBACK Proc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    auto self=reinterpret_cast<PhraseDialog*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE){self=static_cast<PhraseDialog*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);self->window=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
    if(!self)return DefWindowProcW(window,message,wp,lp);
    const auto p=Palette::Get(self->dark);
    if(message==WM_CREATE){
      auto control=[&](const wchar_t* cls,const wchar_t* label,DWORD style,int id,RECT r){auto c=CreateWindowExW(0,cls,label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,r.left,r.top,r.right-r.left,r.bottom-r.top,window,reinterpret_cast<HMENU>(INT_PTR(id)),self->instance,nullptr);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(self->font),TRUE);return c;};
      self->scheme=control(L"COMBOBOX",L"输入方案",CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,31,self->R(120,80,456,280));
      for(auto name:ime::kSchemaLabels)SendMessageW(self->scheme,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
      SendMessageW(self->scheme,CB_SETCURSEL,self->initial,0);
      SendMessageW(self->scheme,CB_SETITEMHEIGHT,WPARAM(-1),self->D(26));
      StyleCombo(self->scheme,self->dark,self->dpi);
      // Edits sit inside the frames with a 10/7 DIP inset.
      self->code=control(L"EDIT",L"",ES_AUTOHSCROLL,32,self->R(130,135,446,153));ImmAssociateContextEx(self->code,nullptr,0);SendMessageW(self->code,EM_SETLIMITTEXT,160,0);
      self->text=control(L"EDIT",L"",ES_AUTOHSCROLL,33,self->R(130,183,446,201));SendMessageW(self->text,EM_SETLIMITTEXT,80,0);
      SendMessageW(self->code,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"a–z，例如 hytx"));
      SendMessageW(self->text,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"1–80 字"));
      self->cancel=control(L"BUTTON",L"取消",BS_OWNERDRAW,IDCANCEL,self->R(240,288,340,324));TrackSurface(self->cancel);
      self->save=control(L"BUTTON",L"添加",BS_OWNERDRAW,IDOK,self->R(352,288,456,324));TrackSurface(self->save);SetFocus(self->code);return 0;
    }
    if(message==WM_ERASEBKGND)return 1;
    if(message==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(window,&ps);RECT r{};GetClientRect(window,&r);Fill(dc,r,Canvas(self->dark));Label(dc,L"把常用的一句，留在本机",self->R(24,20,456,60),self->heading,p.text);
      Label(dc,L"输入方案",self->R(24,80,112,112),self->font,p.text);Label(dc,L"触发编码",self->R(24,128,112,160),self->font,p.text);Label(dc,L"常用句",self->R(24,176,112,208),self->font,p.text);
      const HWND focus=GetFocus();
      Rounded(dc,self->CodeFrame(),self->D(6),p.background,focus==self->code?p.accent:p.border);
      Rounded(dc,self->TextFrame(),self->D(6),p.background,focus==self->text?p.accent:p.border);
      Label(dc,self->error.c_str(),self->R(24,228,456,272),self->caption,self->failed?p.error:p.muted);EndPaint(window,&ps);return 0;}
    if(message==WM_CTLCOLORSTATIC||message==WM_CTLCOLOREDIT||message==WM_CTLCOLORLISTBOX){auto dc=reinterpret_cast<HDC>(wp);SetTextColor(dc,p.text);SetBkColor(dc,p.background);return reinterpret_cast<LRESULT>(self->brush);}
    if(message==WM_MEASUREITEM){reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=self->D(30);return TRUE;}
    if(message==WM_DRAWITEM){auto item=reinterpret_cast<DRAWITEMSTRUCT*>(lp);
      if(item->CtlType==ODT_COMBOBOX){if(item->itemID==UINT(-1))return TRUE;Fill(item->hDC,item->rcItem,(item->itemState&ODS_SELECTED)?p.selection:p.background);wchar_t label[64]{};SendMessageW(item->hwndItem,CB_GETLBTEXT,item->itemID,reinterpret_cast<LPARAM>(label));auto r=item->rcItem;r.left+=self->D(10);Label(item->hDC,label,r,self->font,p.text);return TRUE;}
      wchar_t label[64]{};GetWindowTextW(item->hwndItem,label,64);Fill(item->hDC,item->rcItem,Canvas(self->dark));
      SurfaceButton(item->hDC,item->rcItem,label,self->font,self->D(8),p,item->CtlID==IDOK,false,item->itemState&ODS_SELECTED,SurfaceHot(item->hwndItem),(item->itemState&ODS_FOCUS)!=0);return TRUE;}
    if(message==WM_COMMAND){
      const int id=LOWORD(wp),event=HIWORD(wp);
      if((id==32||id==33)&&(event==EN_SETFOCUS||event==EN_KILLFOCUS)){InvalidateRect(window,nullptr,FALSE);return 0;}
      if(id==IDCANCEL){DestroyWindow(window);return 0;}
      if(id==IDOK){
        wchar_t code[161]{},text[81]{};GetWindowTextW(self->code,code,161);GetWindowTextW(self->text,text,81);CharLowerBuffW(code,DWORD(wcslen(code)));
        std::wstring trimmed_code=code;while(!trimmed_code.empty()&&iswspace(trimmed_code.back()))trimmed_code.pop_back();while(!trimmed_code.empty()&&iswspace(trimmed_code.front()))trimmed_code.erase(trimmed_code.begin());
        std::wstring trimmed_text=text;while(!trimmed_text.empty()&&iswspace(trimmed_text.back()))trimmed_text.pop_back();while(!trimmed_text.empty()&&iswspace(trimmed_text.front()))trimmed_text.erase(trimmed_text.begin());
        auto schema=SendMessageW(self->scheme,CB_GETCURSEL,0,0);
        if(schema==0&&(trimmed_code.size()>4||trimmed_code.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz")!=std::wstring::npos)){
          self->Fail(L"五笔 86 的触发编码需要 1–4 个字母。");SetFocus(self->code);return 0;
        }
        if(schema<0||!LocalLearning::Code(Utf8(trimmed_code.c_str()))){self->Fail(L"编码只能使用 a–z、分号或单引号。");SetFocus(self->code);return 0;}
        if(!LocalLearning::Text(Utf8(trimmed_text.c_str()),true)){self->Fail(L"请输入 1–80 字的常用句。");SetFocus(self->text);return 0;}
        LocalLearning learning(self->root);
        if(!learning.Remember(uint32_t(schema),Utf8(trimmed_code.c_str()),Utf8(trimmed_text.c_str()),true)){self->Fail(L"未能保存，请检查本地目录权限或已有数据。");return 0;}
        self->added=true;DestroyWindow(window);return 0;
      }
    }
    if(message==WM_CLOSE){DestroyWindow(window);return 0;}return DefWindowProcW(window,message,wp,lp);
  }
  bool Show(){
    dpi=owner?GetDpiForWindow(owner):GetDpiForSystem();font=Font(D(14));caption=Font(D(12));heading=Font(D(20),FW_SEMIBOLD);brush=CreateSolidBrush(Palette::Get(dark).background);
    WNDCLASSW wc{};wc.lpfnWndProc=Proc;wc.hInstance=instance;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));wc.lpszClassName=L"YANVY.PhraseDialog";RegisterClassW(&wc);
    RECT r=R(0,0,480,348);DWORD style=WS_CAPTION|WS_SYSMENU;AdjustWindowRectExForDpi(&r,style,FALSE,WS_EX_CONTROLPARENT,dpi);
    window=CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,L"添加常用句",style,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,owner,nullptr,instance,this);
    if(window){BOOL value=dark;DwmSetWindowAttribute(window,20,&value,sizeof(value));CenterSurface(window);EnableWindow(owner,FALSE);ShowWindow(window,SW_SHOW);SetFocus(code);
      MSG msg;while(IsWindow(window)&&GetMessageW(&msg,nullptr,0,0)>0){
        if(msg.message==WM_KEYDOWN&&msg.wParam==VK_RETURN&&!SendMessageW(scheme,CB_GETDROPPEDSTATE,0,0)){
          // Enter activates the focused button; elsewhere it adds.
          SendMessageW(window,WM_COMMAND,GetFocus()==cancel?IDCANCEL:IDOK,0);
        }
        else if(msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE&&!SendMessageW(scheme,CB_GETDROPPEDSTATE,0,0))SendMessageW(window,WM_COMMAND,IDCANCEL,0);
        else if(!IsDialogMessageW(window,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
      }EnableWindow(owner,TRUE);SetForegroundWindow(owner);
    }
    DeleteObject(font);DeleteObject(caption);DeleteObject(heading);DeleteObject(brush);return added;
  }
};
