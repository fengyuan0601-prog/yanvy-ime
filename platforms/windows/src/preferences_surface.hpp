// SPDX-License-Identifier: BSD-3-Clause
// Included in preferences_ui.cpp's private namespace; persistence stays there.
enum {SchemeCard=210};
struct View {
  HINSTANCE instance{};HWND window{},status_window{},font_box{},theme_box{},save{};UINT dpi=96;int page=0;
  HFONT body{},title{},caption{},strong{},brand{};HICON icon{};
  HBRUSH background=nullptr,card=nullptr;
  Preferences saved,current;CandidateView preview;
  std::filesystem::path preview_root;
  std::wstring status=L"选择一种输入方式，保存后即可使用。";
  std::vector<HWND> scheme_controls,appearance_controls,learning_controls;
  std::vector<LearnedPhrase> phrases;HWND phrase_list=nullptr;bool learning_error=false;HIMAGELIST row_height=nullptr;
  std::filesystem::path UserRoot()const{return preview_root.empty()?UserDataRoot():preview_root;}
  void ReloadPhrases(){
    phrases.clear();learning_error=false;ListView_DeleteAllItems(phrase_list);
    try{LocalLearning data(UserRoot());phrases=data.Entries();
      std::stable_sort(phrases.begin(),phrases.end(),[](const auto& a,const auto& b){return a.manual!=b.manual?a.manual>b.manual:a.count!=b.count?a.count>b.count:a.order>b.order;});
      for(size_t i=0;i<phrases.size();++i){auto text=Wide(phrases[i].text);LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=int(i);item.pszText=text.data();ListView_InsertItem(phrase_list,&item);
        auto code=Wide(phrases[i].code),count=phrases[i].manual?L"手动":std::to_wstring(phrases[i].count);ListView_SetItemText(phrase_list,int(i),1,code.data());ListView_SetItemText(phrase_list,int(i),2,const_cast<wchar_t*>(ime::kSchemaShortLabels[phrases[i].schema]));ListView_SetItemText(phrase_list,int(i),3,count.data());
      }
    }catch(...){learning_error=true;status=L"本地学习数据暂不可读；输入仍可使用。可清除数据后重新学习。";}
  }
  ~View(){ClearFonts();if(background)DeleteObject(background);if(card)DeleteObject(card);if(row_height)ImageList_Destroy(row_height);}
  bool Dark()const{return IsDark(current.display);}
  int D(int n)const{return MulDiv(n,int(dpi),96);}RECT R(int l,int t,int r,int b)const{return {D(l),D(t),D(r),D(b)};}
  void ClearFonts(){for(auto font:{body,title,caption,strong,brand})if(font)DeleteObject(font);}
  void Fonts(){ClearFonts();body=Font(D(14));title=Font(D(28),FW_SEMIBOLD);caption=Font(D(12));strong=Font(D(15),FW_SEMIBOLD);brand=Font(D(20),FW_SEMIBOLD);
    icon=static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(1),IMAGE_ICON,D(36),D(36),LR_SHARED));}
  HWND Control(const wchar_t* cls,const wchar_t* text,DWORD style,int id){
    auto control=CreateWindowExW(0,cls,text,WS_CHILD|WS_VISIBLE|style,0,0,1,1,window,reinterpret_cast<HMENU>(INT_PTR(id)),instance,nullptr);
    SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(body),TRUE);TrackSurface(control);return control;
  }
  void Text(HDC dc,const wchar_t* text,RECT rect,HFONT font,COLORREF color,bool wrap=false){
    if(!wrap){Label(dc,text,rect,font,color);return;}auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,color);DrawTextW(dc,text,-1,&rect,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX);SelectObject(dc,old);
  }
  void UpdatePreview(){Response sample;sample.count=1;sample.last_page=1;wcscpy_s(sample.input,ime::kSchemaExamples[current.schema]);wcscpy_s(sample.preedit,ime::kSchemaExamples[current.schema]);wcscpy_s(sample.candidates[0],L"你好");preview.Set(sample,current.schema,false,current.display,dpi,icon);}
  void Sync(){
    const bool pending_learning=current.learning!=saved.learning;
    saved.learning=LearningEnabled(UserRoot());
    if(!pending_learning)current.learning=saved.learning;
    BOOL dark=Dark();DwmSetWindowAttribute(window,20,&dark,sizeof(dark));
    StyleCombo(font_box,dark,dpi);StyleCombo(theme_box,dark,dpi);
    const auto p=Palette::Get(Dark());if(background)DeleteObject(background);if(card)DeleteObject(card);background=CreateSolidBrush(Canvas(Dark()));card=CreateSolidBrush(p.background);
    for(uint32_t i=0;i<scheme_controls.size();++i){auto name=std::wstring(ime::kSchemaLabels[i])+(current.schema==i?L" · 已选择":L" · 选择此方案");SetWindowTextW(scheme_controls[i],name.c_str());ShowWindow(scheme_controls[i],page==0?SW_SHOW:SW_HIDE);}
    for(auto control:appearance_controls)ShowWindow(control,page==1?SW_SHOW:SW_HIDE);
    for(auto control:learning_controls)ShowWindow(control,page==2?SW_SHOW:SW_HIDE);
    ShowWindow(phrase_list,page==2&&!phrases.empty()?SW_SHOW:SW_HIDE);
    SetWindowTextW(GetDlgItem(window,LearningToggle),saved.learning?L"暂停学习":current.learning?L"待保存 · 点击取消":L"开启学习");
    SetWindowTheme(phrase_list,Dark()?L"DarkMode_Explorer":L"Explorer",nullptr);ListView_SetBkColor(phrase_list,p.background);ListView_SetTextBkColor(phrase_list,p.background);ListView_SetTextColor(phrase_list,p.text);
    EnableWindow(GetDlgItem(window,DeletePhrase),ListView_GetNextItem(phrase_list,-1,LVNI_SELECTED)>=0);EnableWindow(GetDlgItem(window,ClearPhrases),!phrases.empty()||learning_error);
    SendMessageW(font_box,CB_SETCURSEL,current.display.font_size-12,0);SendMessageW(theme_box,CB_SETCURSEL,current.display.theme,0);
    EnableWindow(save,page==0||!current.Equals(saved));ShowWindow(save,page==3?SW_HIDE:SW_SHOW);ShowWindow(GetDlgItem(window,ResetButton),page>=2?SW_HIDE:SW_SHOW);
    SetWindowTextW(status_window,status.c_str());UpdatePreview();InvalidateRect(window,nullptr,FALSE);
    for(auto id:{NavInput,NavAppearance,NavLearning,NavAbout,SaveButton,ResetButton,HelpButton,LearningToggle,AddPhrase,DeletePhrase,ClearPhrases,OpenLearningFolder,RefreshPhrases})InvalidateRect(GetDlgItem(window,id),nullptr,FALSE);
  }
  void Choose(uint32_t schema){current.schema=schema;if(schema){current.pinyin=schema;if(schema>=2)current.double_schema=schema;}status=std::wstring(L"已选择")+ime::kSchemaLabels[schema]+L"，保存后下次输入生效。";Sync();}
  void Changed(){status=L"预览已更新，保存后生效。";Sync();}
  void Layout(){
    auto place=[&](int id,RECT r){auto c=GetDlgItem(window,id);SetWindowPos(c,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(body),TRUE);};
    place(NavInput,R(16,120,160,164));place(NavAppearance,R(16,176,160,220));place(NavLearning,R(16,232,160,276));place(NavAbout,R(16,288,160,332));
    place(SchemeCard+1,R(212,140,514,242));place(SchemeCard,R(530,140,832,242));
    place(SchemeCard+2,R(212,290,408,390));place(SchemeCard+3,R(424,290,620,390));place(SchemeCard+4,R(636,290,832,390));
    place(FontBox,R(660,126,812,300));place(ThemeBox,R(636,208,812,380));
    SendMessageW(font_box,CB_SETITEMHEIGHT,WPARAM(-1),D(32));SendMessageW(theme_box,CB_SETITEMHEIGHT,WPARAM(-1),D(32));
    place(ResetButton,R(212,544,316,582));place(HelpButton,page>=2?R(212,544,316,582):R(328,544,432,582));place(SaveButton,R(688,544,832,582));
    place(120,R(212,594,832,616));SendMessageW(status_window,WM_SETFONT,reinterpret_cast<WPARAM>(caption),TRUE);
    place(LearningToggle,R(632,136,812,176));place(PhraseList,R(212,248,832,412));
    place(AddPhrase,R(212,424,332,460));place(DeletePhrase,R(344,424,456,460));place(ClearPhrases,R(468,424,588,460));place(RefreshPhrases,R(720,424,832,460));place(OpenLearningFolder,R(448,544,612,582));
    auto next=ImageList_Create(1,D(32),ILC_COLOR32,1,1);ListView_SetImageList(phrase_list,next,LVSIL_SMALL);if(row_height)ImageList_Destroy(row_height);row_height=next;
    int widths[]={D(278),D(130),D(100),D(80)};for(int i=0;i<4;++i)ListView_SetColumnWidth(phrase_list,i,widths[i]);Sync();
  }
  void Paint(){
    PAINTSTRUCT paint{};HDC dc=BeginPaint(window,&paint);RECT bounds{};GetClientRect(window,&bounds);HDC buffer=CreateCompatibleDC(dc);auto bitmap=CreateCompatibleBitmap(dc,bounds.right,bounds.bottom);auto old=SelectObject(buffer,bitmap);const auto p=Palette::Get(Dark());
    Fill(buffer,bounds,Canvas(Dark()));Fill(buffer,R(0,0,176,620),p.background);Fill(buffer,R(175,0,176,620),p.line);
    if(icon)DrawIconEx(buffer,D(22),D(29),icon,D(36),D(36),0,nullptr,DI_NORMAL);
    Text(buffer,L"言舟",R(68,25,156,55),brand,p.text);Text(buffer,L"YANVY",R(69,56,156,77),caption,p.muted);
    Rounded(buffer,R(20,480,156,551),D(10),p.chip,p.chip);Text(buffer,L"离线 · 本机转换",R(32,491,150,516),caption,p.text);Text(buffer,saved.learning?L"本地学习已开启":L"本地学习已关闭",R(32,518,154,541),caption,p.muted);
    Text(buffer,L"一念开物 · IDEORIN",R(22,579,167,606),caption,p.muted);
    const wchar_t* heading=page==0?L"找到顺手的输入方式":page==1?L"看得清楚，用得舒服":page==2?L"越用越顺手，记忆留在本机":L"让表达，有自己的空间。";
    Text(buffer,heading,R(212,26,704,66),title,p.text);Label(buffer,kVersion,R(704,30,832,58),caption,p.muted,DT_RIGHT);
    Text(buffer,page==0?L"全拼、双拼与五笔，一眼找到你的习惯。":page==1?L"调整候选文字与配色，效果在下方实时预览。":page==2?L"常选的词更靠前，常说的话随手就能找到。":L"言舟 · YANVY   /   免费开源的本地输入法",R(212,73,832,98),body,p.muted);
    if(page==0){
      Text(buffer,L"常用输入",R(212,108,832,132),caption,p.muted);Text(buffer,L"双拼方案",R(212,258,500,282),caption,p.muted);Label(buffer,L"熟悉双拼键位时选择",R(500,258,832,282),caption,p.muted,DT_RIGHT);
      Rounded(buffer,R(212,418,832,506),D(12),p.background,p.border);
      Text(buffer,L"中文 / English",R(230,430,490,458),strong,p.text);Rounded(buffer,R(648,433,812,461),D(6),p.chip,p.chip);Label(buffer,L"Ctrl + 空格",R(648,433,812,461),caption,p.accent,DT_CENTER);
      Text(buffer,L"左键切换中英，右键打开设置。临时切换仅在当前应用中生效。",R(230,467,812,490),caption,p.muted);
    }else if(page==1){
      Rounded(buffer,R(212,112,832,264),D(12),p.background,p.border);Text(buffer,L"候选字号",R(232,126,620,156),strong,p.text);Text(buffer,L"12–32，按你的阅读习惯调整",R(232,165,620,187),caption,p.muted);
      Fill(buffer,R(232,194,812,195),p.line);Text(buffer,L"候选配色",R(232,211,610,240),strong,p.text);
      Text(buffer,L"实时预览",R(212,280,600,305),caption,p.muted);Label(buffer,L"示例文字 · 不产生真实输入",R(510,280,832,305),caption,p.muted,DT_RIGHT);
      RECT area=R(212,316,832,518);Rounded(buffer,area,D(12),p.chip,p.line);auto size=preview.Measure(buffer,D(580),D(180));int x=(area.left+area.right-size.cx)/2,y=(area.top+area.bottom-size.cy)/2;preview.Draw(buffer,{x,y,x+size.cx,y+size.cy});
    }else if(page==2){
      Rounded(buffer,R(212,112,832,208),D(12),p.background,p.border);
      Text(buffer,L"本地词句学习",R(232,128,612,156),strong,p.text);
      Text(buffer,L"保存已确认的中文词句与次数，仅在这台电脑使用",R(232,168,816,192),caption,p.muted);
      auto count=std::wstring(L"已保存 ")+std::to_wstring(phrases.size())+L" 条";
      Text(buffer,L"我的词句",R(212,216,500,242),strong,p.text);Label(buffer,count.c_str(),R(500,216,832,242),caption,p.muted,DT_RIGHT);
      if(phrases.empty()){
        Rounded(buffer,R(212,248,832,412),D(10),p.background,p.border);
        Label(buffer,learning_error?L"暂时无法读取本地词句":L"从你确认的第一个词开始",R(236,280,808,316),strong,p.text,DT_CENTER);
        Label(buffer,learning_error?L"原有文件仍保留，可清除后重新开始":(saved.learning?L"确认上屏的词句会在这里显示，也可先添加常用句":L"开启并保存后开始学习，也可以先添加常用句"),R(236,328,808,360),caption,p.muted,DT_CENTER);
      }
      Text(buffer,L"只在本机加密保存；不上传，不读取文档或剪贴板。",R(212,476,832,500),caption,p.muted);
      Text(buffer,L"密码、隐私字段跳过学习；暂停后保留词句，可随时清除。",R(212,500,832,524),caption,p.muted);
    }else{
      Rounded(buffer,R(212,120,832,286),D(14),p.background,p.border);
      if(icon)DrawIconEx(buffer,D(236),D(144),icon,D(52),D(52),0,nullptr,DI_NORMAL);
      Text(buffer,L"言舟 · YANVY",R(310,140,802,176),brand,p.text);Text(buffer,L"让文字顺畅落下，让表达轻松一点。",R(310,182,802,209),body,p.muted);
      const wchar_t platform[]=L"Windows 11 x64 · ";
      SIZE span{};auto old=SelectObject(buffer,caption);
      GetTextExtentPoint32W(buffer,platform,int(std::size(platform)-1),&span);SelectObject(buffer,old);
      Text(buffer,platform,R(236,235,530,262),caption,p.muted);
      Label(buffer,kVersion,{D(236)+span.cx,D(235),D(520),D(262)},caption,p.accent);Text(buffer,L"安装包未签名",R(530,235,802,262),caption,p.muted);
      const wchar_t* labels[]={L"本机转换",L"本地词句",L"免费开源"};const wchar_t* notes[]={L"输入与候选在本地处理",L"学习由你开启，记忆由你管理",L"无广告，无需登录"};
      for(int i=0;i<3;++i){int y=309+i*58;Text(buffer,labels[i],R(216,y,355,y+29),strong,p.text);Text(buffer,notes[i],R(360,y,832,y+29),body,p.muted);if(i<2)Fill(buffer,R(212,y+43,832,y+44),p.line);}
      Text(buffer,L"原创核心与文档：BSD-3-Clause。Windows 衍生前端及双拼方案保留 GPL 许可。\n完整来源、许可证和适用范围随安装包提供。",R(212,493,832,535),caption,p.muted,true);
    }
    if(page!=3)Fill(buffer,R(212,530,832,531),p.line);
    BitBlt(dc,0,0,bounds.right,bounds.bottom,buffer,0,0,SRCCOPY);SelectObject(buffer,old);DeleteObject(bitmap);DeleteDC(buffer);EndPaint(window,&paint);
  }
  void DrawControl(DRAWITEMSTRUCT& item){
    const auto p=Palette::Get(Dark());const bool focus=(item.itemState&ODS_FOCUS)&&!(item.itemState&ODS_NOFOCUSRECT)&&
        !(SendMessageW(window,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS),disabled=item.itemState&ODS_DISABLED,pressed=item.itemState&ODS_SELECTED,hot=SurfaceHot(item.hwndItem);
    if(item.CtlID>=SchemeCard&&item.CtlID<SchemeCard+ime::kSchemaCount){
      const uint32_t schema=item.CtlID-SchemeCard;const bool selected=schema==current.schema;auto rect=item.rcItem;
      Fill(item.hDC,rect,Canvas(Dark()));Rounded(item.hDC,rect,D(11),selected?p.selection:hot?p.hover:p.background,selected||focus?p.accent:p.border);
      const wchar_t* descriptions[]={L"按字形编码，纯五笔86",L"完整拼音，轻松上手",L"小鹤键位",L"自然码键位",L"微软键位"};
      RECT name{D(16),D(12),rect.right-D(32),D(40)};Label(item.hDC,ime::kSchemaLabels[schema],name,strong,selected?p.selection_text:p.text);
      RECT detail{D(16),D(42),rect.right-D(12),D(64)};Label(item.hDC,descriptions[schema],detail,caption,p.muted);
      const auto example=std::wstring(ime::kSchemaExamples[schema])+L"  →  你好";Label(item.hDC,example.c_str(),{D(16),D(68),rect.right-D(12),D(91)},caption,selected?p.accent:p.muted);
      RECT mark{rect.right-D(31),D(16),rect.right-D(13),D(34)};Rounded(item.hDC,mark,D(9),selected?p.accent:p.background,selected?p.accent:p.border);if(selected)Label(item.hDC,L"✓",mark,caption,p.badge_text,DT_CENTER);
      if(focus){InflateRect(&rect,-D(4),-D(4));FocusOutline(item.hDC,rect,D(8),p.accent);}return;
    }
    if(item.CtlID==FontBox||item.CtlID==ThemeBox){if(item.itemID==UINT(-1))return;Fill(item.hDC,item.rcItem,(item.itemState&ODS_SELECTED)?p.selection:p.background);wchar_t text[80]{};SendMessageW(item.hwndItem,CB_GETLBTEXT,item.itemID,reinterpret_cast<LPARAM>(text));auto r=item.rcItem;r.left+=D(10);Label(item.hDC,text,r,body,(item.itemState&ODS_DISABLED)?p.muted:p.text);return;}
    wchar_t text[80]{};GetWindowTextW(item.hwndItem,text,80);const bool nav=item.CtlID>=NavInput&&item.CtlID<=NavAbout;
    if(nav){const bool selected=int(item.CtlID)-NavInput==page;Fill(item.hDC,item.rcItem,p.background);Rounded(item.hDC,item.rcItem,D(8),selected?p.selection:hot?p.hover:p.background,selected?p.selection:p.background);auto r=item.rcItem;r.left+=D(18);Label(item.hDC,text,r,strong,selected?p.accent:p.muted);if(selected)Fill(item.hDC,{D(4),D(12),D(7),D(32)},p.accent);if(focus){r=item.rcItem;InflateRect(&r,-D(3),-D(3));FocusOutline(item.hDC,r,D(6),p.accent);}return;}
    Fill(item.hDC,item.rcItem,Canvas(Dark()));SurfaceButton(item.hDC,item.rcItem,text,(item.CtlID>=LearningToggle&&item.CtlID<=RefreshPhrases)?body:strong,D(8),p,item.CtlID==SaveButton||(item.CtlID==LearningToggle&&saved.learning),disabled,pressed,hot,focus);
  }
};
LRESULT CALLBACK Proc(HWND window,UINT message,WPARAM wp,LPARAM lp){
  auto v=reinterpret_cast<View*>(GetWindowLongPtrW(window,GWLP_USERDATA));if(message==WM_NCCREATE){v=static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);v->window=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(v));}if(!v)return DefWindowProcW(window,message,wp,lp);
  if(message==WM_CREATE){v->dpi=FitSurfaceDpi(window,GetDpiForWindow(window),860,620);v->Fonts();auto root=v->preview_root.empty()?PreferenceRoot(ModuleDir()):v->preview_root;v->saved.display=ReadAppearance(root);v->saved.schema=ReadSchemaPreference(root);v->saved.pinyin=v->saved.schema?v->saved.schema:ReadPinyinSchemaPreference(root);v->saved.double_schema=v->saved.pinyin>=2?v->saved.pinyin:ReadDoubleSchemaPreference(root);v->saved.learning=LearningEnabled(root);v->current=v->saved;
    for(auto item:{std::pair<int,const wchar_t*>{NavInput,L"输入方式"},{NavAppearance,L"外观与显示"},{NavLearning,L"本地学习"},{NavAbout,L"关于言舟"}})v->Control(L"BUTTON",item.second,BS_OWNERDRAW|WS_TABSTOP,item.first);
    v->scheme_controls.resize(ime::kSchemaCount);for(uint32_t i:{1u,0u,2u,3u,4u})v->scheme_controls[i]=v->Control(L"BUTTON",ime::kSchemaLabels[i],BS_OWNERDRAW|WS_TABSTOP,SchemeCard+int(i));
    v->font_box=v->Control(L"COMBOBOX",L"候选字号",CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_TABSTOP|WS_VSCROLL,FontBox);for(int i=12;i<=32;++i){auto text=std::to_wstring(i)+L"  号";SendMessageW(v->font_box,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text.c_str()));}
    v->theme_box=v->Control(L"COMBOBOX",L"候选配色",CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_TABSTOP,ThemeBox);for(auto text:{L"跟随系统",L"浅色 · 云白",L"深色 · 夜航"})SendMessageW(v->theme_box,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
    for(auto item:{std::pair<int,const wchar_t*>{ResetButton,L"恢复默认"},{HelpButton,L"使用说明"},{SaveButton,L"保存并应用"}}){auto control=v->Control(L"BUTTON",item.second,BS_OWNERDRAW|WS_TABSTOP,item.first);if(item.first==SaveButton)v->save=control;}
    for(auto item:{std::pair<int,const wchar_t*>{LearningToggle,L"本地学习"},{AddPhrase,L"添加常用句"},{DeletePhrase,L"删除选中"},{ClearPhrases,L"清除全部"},{OpenLearningFolder,L"打开数据位置"},{RefreshPhrases,L"刷新列表"}})v->learning_controls.push_back(v->Control(L"BUTTON",item.second,BS_OWNERDRAW|WS_TABSTOP,item.first));
    v->phrase_list=v->Control(WC_LISTVIEWW,L"我的本地词句",LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_SHAREIMAGELISTS|WS_TABSTOP,PhraseList);ListView_SetExtendedListViewStyle(v->phrase_list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
    const wchar_t* names[]={L"词语 / 常用句",L"编码",L"输入方案",L"次数 / 来源"};for(int i=0;i<4;++i){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH;c.cx=v->D(100);c.pszText=const_cast<wchar_t*>(names[i]);ListView_InsertColumn(v->phrase_list,i,&c);}v->ReloadPhrases();
    v->appearance_controls={v->font_box,v->theme_box};v->status_window=v->Control(L"STATIC",L"",SS_LEFT|SS_CENTERIMAGE,120);v->Layout();return 0;}
  if(message==WM_ERASEBKGND)return 1;
  if(message==WM_PAINT){v->Paint();return 0;}
  if(message==WM_CTLCOLORSTATIC||message==WM_CTLCOLORBTN||message==WM_CTLCOLORLISTBOX){const auto p=Palette::Get(v->Dark());auto dc=reinterpret_cast<HDC>(wp);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,p.text);SetBkColor(dc,p.background);return reinterpret_cast<LRESULT>(reinterpret_cast<HWND>(lp)==v->status_window?v->background:v->card);}
  if(message==WM_MEASUREITEM){auto item=reinterpret_cast<MEASUREITEMSTRUCT*>(lp);item->itemHeight=v->D(30);return TRUE;}
  if(message==WM_DRAWITEM){v->DrawControl(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}
  if(message==WM_DPICHANGED){v->dpi=FitSurfaceDpi(window,HIWORD(wp),860,620);RECT r{0,0,v->D(860),v->D(620)};AdjustWindowRectExForDpi(&r,GetWindowLongW(window,GWL_STYLE),FALSE,0,HIWORD(wp));auto suggested=reinterpret_cast<RECT*>(lp);SetWindowPos(window,nullptr,suggested->left,suggested->top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);v->Fonts();v->Layout();return 0;}
  if(message==WM_SETTINGCHANGE){v->Sync();return 0;}
  if(message==WM_NOTIFY&&reinterpret_cast<NMHDR*>(lp)->idFrom==PhraseList){if(reinterpret_cast<NMHDR*>(lp)->code==LVN_ITEMCHANGED)EnableWindow(GetDlgItem(window,DeletePhrase),ListView_GetNextItem(v->phrase_list,-1,LVNI_SELECTED)>=0);return 0;}
  if(message==WM_COMMAND){int id=LOWORD(wp),event=HIWORD(wp);
    if(id>=NavInput&&id<=NavAbout){v->page=id-NavInput;v->status.clear();
      if(v->page==2){v->ReloadPhrases();if(!v->learning_error)v->status=L"开启学习需保存。暂停立即生效。";}v->Layout();return 0;}
    if(id==LearningToggle){
      const auto user=v->UserRoot();
      if(LearningEnabled(user)){
        auto paused=v->saved;
        paused.learning=false;
        if(EnsureUserSettings(ModuleDir(),user)&&SavePreferences(user/L"settings.ini",paused,false,LearningWrite::only)){
          v->saved.learning=v->current.learning=false;
          v->status=L"已暂停学习和个人候选，已保存的词句仍可管理。";
        }else v->status=L"未能暂停学习，请检查设置目录的写入权限。";
      }else{
        v->current.learning=!v->current.learning;
        v->status=v->current.learning?L"已选中开启学习。请保存并应用。":L"已取消开启学习。";
      }
      v->Sync();return 0;
    }
    if(id==RefreshPhrases){v->ReloadPhrases();if(!v->learning_error)v->status=L"已刷新本地词句。";v->Sync();return 0;}
    if(id==AddPhrase){PhraseDialog dialog{v->instance,window};dialog.root=v->UserRoot();dialog.initial=v->current.schema;dialog.dark=v->Dark();if(dialog.Show()){v->ReloadPhrases();v->status=v->saved.learning?L"常用句已保存在本机，下次输入对应编码即可选择。":L"常用句已保存。开启本地学习并保存后，输入对应编码即可使用。";}v->Sync();return 0;}
    if(id==DeletePhrase){int selected=ListView_GetNextItem(v->phrase_list,-1,LVNI_SELECTED);if(selected>=0&&size_t(selected)<v->phrases.size()&&MessageBoxW(window,L"删除选中的本地词句？以后再次使用时仍可能重新学到。",L"删除本地词句",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES){LocalLearning data(v->UserRoot());v->status=(EnsureUserSettings(ModuleDir(),v->UserRoot())&&SavePreferences(v->UserRoot()/L"settings.ini",v->saved,false,LearningWrite::invalidate)&&data.Remove(v->phrases[size_t(selected)]))?L"已删除选中的本地词句。":L"未能删除，请检查本地目录权限。";v->ReloadPhrases();v->Sync();}return 0;}
    if(id==ClearPhrases){if(MessageBoxW(window,L"清除所有学习词句与手动常用句，同时暂停学习？此操作无法撤销。",L"清除本地记忆",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES){auto value=v->saved;value.learning=false;if(EnsureUserSettings(ModuleDir(),v->UserRoot())&&SavePreferences(v->UserRoot()/L"settings.ini",value,false,LearningWrite::reset)){v->current.learning=v->saved.learning=false;LocalLearning data(v->UserRoot());v->status=data.Clear()?L"已清除全部本地词句，并暂停学习。":L"学习已暂停；清除文件失败，请检查目录权限后重试。";}else v->status=L"未能暂停学习，未执行清除。请检查设置目录权限。";v->ReloadPhrases();v->Sync();}return 0;}
    if(id==OpenLearningFolder){auto root=v->UserRoot();if(!root.empty()&&PlainLocalPath(root)&&EnsureUserSettings(ModuleDir(),root))ShellExecuteW(window,L"open",root.c_str(),nullptr,nullptr,SW_SHOWNORMAL);return 0;}
    if(id>=SchemeCard&&id<SchemeCard+int(ime::kSchemaCount)){v->Choose(uint32_t(id-SchemeCard));return 0;}
    if((id==FontBox||id==ThemeBox)&&event==CBN_SELCHANGE){v->current.display.font_size=12+int(SendMessageW(v->font_box,CB_GETCURSEL,0,0));v->current.display.theme=int(SendMessageW(v->theme_box,CB_GETCURSEL,0,0));v->Changed();return 0;}
    if(id==ResetButton){if(v->page==0){v->current.schema=v->current.pinyin=1;v->current.double_schema=2;}else if(v->page==1)v->current.display={};v->Changed();return 0;}
    if(id==SaveButton){bool apply=v->page==0||v->current.schema!=v->saved.schema||v->current.pinyin!=v->saved.pinyin||v->current.double_schema!=v->saved.double_schema;auto user=v->preview_root.empty()?UserDataRoot():v->preview_root;
      if(EnsureUserSettings(ModuleDir(),user)&&SavePreferences(user/L"settings.ini",v->current,apply,v->current.learning!=v->saved.learning?LearningWrite::change:LearningWrite::preserve)){v->current.learning=LearningEnabled(user);v->saved=v->current;v->status=v->page==2?(v->current.learning?L"已开启本地学习。只有确认的中文词句会保存在本机。":L"已暂停本地学习和个人候选；已有词句仍保留。稍后可继续。"):L"✓ 已保存。下次输入生效，当前未确认的编码会取消。";}else v->status=L"保存失败，请检查设置目录的写入权限。";v->Sync();return 0;}
    if(id==HelpButton){auto file=ModuleDir()/L"TESTING.txt";ShellExecuteW(window,L"open",file.c_str(),nullptr,nullptr,SW_SHOWNORMAL);return 0;}
  }
  if(message==WM_CLOSE){
    if(!v->current.Equals(v->saved)){
      const int answer=MessageBoxW(window,L"是否保存尚未应用的更改？",L"言舟 · 设置",MB_YESNOCANCEL|MB_ICONQUESTION|MB_DEFBUTTON3);
      if(answer==IDYES){
        SendMessageW(window,WM_COMMAND,SaveButton,0);
        if(!v->current.Equals(v->saved))return 0;
      }else if(answer!=IDNO)return 0;
    }
    DestroyWindow(window);return 0;
  }
  if(message==WM_DESTROY){PostQuitMessage(0);return 0;}return DefWindowProcW(window,message,wp,lp);
}
