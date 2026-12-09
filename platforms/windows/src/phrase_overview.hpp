// SPDX-License-Identifier: BSD-3-Clause
// Included by the private settings View.
static constexpr int DetailRows=5;
static constexpr UINT_PTR LoadTimer=301,SearchTimer=302,DetailTimer=303,SaveTimer=304;
struct PhraseRow {
  LearnedPhrase value;
  std::array<std::wstring,4> cells;
  std::wstring searchable;
};
std::vector<PhraseRow> phrases;
std::vector<size_t> matches;
std::future<std::vector<LearnedPhrase>> phrase_load;
std::future<PhraseEditResult> phrase_save;
std::optional<LearnedPhrase> expanded,edit_result;
HWND phrase_list{},phrase_canvas{},source_filter{},phrase_sort{},phrase_search{};
HWND scheme_name{},code_name{},text_name{},edit_schema{},edit_code{},edit_text{};
HWND edit_action{},edit_cancel{},edit_feedback{};
std::vector<HWND> detail_controls;
HIMAGELIST row_height{};
int detail_index=-1,return_top=0;
bool learning_error=false,loaded_phrases=false,editing=false,saving_phrase=false,reload_requested=false;
ULONGLONG reveal_at=0;

static std::wstring WindowText(HWND control){
  std::wstring value(size_t(GetWindowTextLengthW(control))+1,L'\0');
  value.resize(size_t(GetWindowTextW(control,value.data(),int(value.size()))));
  return value;
}
static std::wstring Fold(std::wstring value){
  if(!value.empty())CharLowerBuffW(value.data(),DWORD(value.size()));
  return value;
}
static std::wstring Trim(std::wstring value){
  while(!value.empty()&&iswspace(value.back()))value.pop_back();
  size_t start=0;while(start<value.size()&&iswspace(value[start]))++start;
  return value.substr(start);
}
void CreatePhraseControls(){
  auto add=[&](const wchar_t* cls,const wchar_t* label,DWORD style,int id){
    auto result=Control(cls,label,style,id);learning_controls.push_back(result);return result;
  };
  // Text boxes are borderless; their rounded frames are painted by the page
  // (search) or the detail panel (code, text) so all fields share one style.
  phrase_search=add(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,PhraseSearch);
  SendMessageW(phrase_search,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"搜索词句、编码或方案"));
  SendMessageW(phrase_search,EM_SETLIMITTEXT,160,0);
  constexpr DWORD combo=CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_TABSTOP|WS_VSCROLL;
  source_filter=add(L"COMBOBOX",L"词句来源",combo,PhraseFilter);
  phrase_sort=add(L"COMBOBOX",L"词句排序",combo,PhraseSort);
  for(auto name:{L"全部词句",L"常用句",L"自动学习"})ComboAdd(source_filter,name);
  for(auto name:{L"按常用",L"按词句",L"按编码"})ComboAdd(phrase_sort,name);
  SendMessageW(source_filter,CB_SETCURSEL,0,0);SendMessageW(phrase_sort,CB_SETCURSEL,0,0);
  phrase_list=Control(WC_LISTVIEWW,L"我的本地词句",
      LVS_REPORT|LVS_OWNERDATA|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_SHAREIMAGELISTS|WS_CLIPSIBLINGS|WS_TABSTOP,PhraseList);
  ListView_SetExtendedListViewStyle(phrase_list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
  const wchar_t* names[]={L"词句",L"编码",L"输入方案",L"次数"};
  for(int i=0;i<4;++i){
    LVCOLUMNW column{};column.mask=LVCF_TEXT|LVCF_WIDTH;column.cx=D(100);
    column.pszText=const_cast<wchar_t*>(names[i]);ListView_InsertColumn(phrase_list,i,&column);
  }
  SetWindowSubclass(phrase_list,[](HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR context)->LRESULT{
    auto* view=reinterpret_cast<View*>(context);
    if(m==WM_NOTIFY){
      auto* notice=reinterpret_cast<NMHDR*>(l);
      if(notice->hwndFrom==ListView_GetHeader(h)&&notice->code==NM_CUSTOMDRAW)
        return view->DrawHeader(*reinterpret_cast<NMCUSTOMDRAW*>(l));
    }
    auto result=DefSubclassProc(h,m,w,l);
    if(m==WM_VSCROLL||m==WM_MOUSEWHEEL||m==WM_KEYDOWN||m==LVM_SCROLL||m==LVM_ENSUREVISIBLE)
      PostMessageW(view->window,WM_APP+18,0,0);
    return result;
  },1,reinterpret_cast<DWORD_PTR>(this));
  phrase_canvas=Control(L"STATIC",L"",SS_OWNERDRAW|WS_CLIPSIBLINGS,PhrasePanel);
  auto field=[&](const wchar_t* cls,const wchar_t* label,DWORD style,int id){
    auto h=Control(cls,label,style,id);detail_controls.push_back(h);return h;
  };
  scheme_name=field(L"STATIC",L"输入方案",SS_LEFT|SS_CENTERIMAGE,PhraseSchemaLabel);
  edit_schema=field(L"COMBOBOX",L"输入方案",combo,PhraseSchema);
  for(auto name:ime::kSchemaLabels)ComboAdd(edit_schema,name);
  code_name=field(L"STATIC",L"触发编码",SS_LEFT|SS_CENTERIMAGE,PhraseCodeLabel);
  edit_code=field(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,PhraseCode);
  text_name=field(L"STATIC",L"词句",SS_LEFT|SS_CENTERIMAGE,PhraseTextLabel);
  edit_text=field(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,PhraseText);
  SendMessageW(edit_code,EM_SETLIMITTEXT,160,0);SendMessageW(edit_text,EM_SETLIMITTEXT,80,0);
  ImmAssociateContextEx(edit_code,nullptr,0);
  edit_feedback=field(L"STATIC",L"",SS_LEFT|SS_CENTERIMAGE,PhraseFeedback);
  edit_cancel=field(L"BUTTON",L"收起",BS_OWNERDRAW|WS_TABSTOP,PhraseCancel);
  edit_action=field(L"BUTTON",L"编辑词句",BS_OWNERDRAW|WS_TABSTOP,PhraseAction);
  for(auto h:detail_controls)ShowWindow(h,SW_HIDE);
  ShowWindow(phrase_canvas,SW_HIDE);
}
static void ComboAdd(HWND combo,const wchar_t* value){
  SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value));
}
void ReadPhrases(){
  if(phrase_load.valid()){reload_requested=true;return;}
  learning_error=false;
  phrase_load=std::async(std::launch::async,[root=UserRoot()]{return LocalLearning(root).ReadForManagement();});
  SetTimer(window,LoadTimer,32,nullptr);InvalidateRect(window,nullptr,FALSE);
}
int MatchIndex(const LearnedPhrase& key)const{
  for(size_t i=0;i<matches.size();++i)if(SamePhrase(phrases[matches[i]].value,key))return int(i);
  return -1;
}
int DataIndex(int item)const{
  if(item<0)return -1;
  if(detail_index>=0&&item>detail_index){
    if(item<=detail_index+DetailRows)return -1;
    item-=DetailRows;
  }
  return size_t(item)<matches.size()?item:-1;
}
// Inverse of DataIndex: list rows below an open panel are shifted by its rows.
int ItemIndex(int data)const{
  if(data<0)return -1;
  return detail_index>=0&&data>detail_index?data+DetailRows:data;
}
const LearnedPhrase* SelectedPhrase()const{
  const int index=DataIndex(ListView_GetNextItem(phrase_list,-1,LVNI_SELECTED));
  return index<0?nullptr:&phrases[matches[size_t(index)]].value;
}
void StackRows(int top,int selection){
  ListView_SetItemState(phrase_list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
  ListView_SetItemCountEx(phrase_list,int(matches.size())+(detail_index>=0?DetailRows:0),
      LVSICF_NOINVALIDATEALL|LVSICF_NOSCROLL);
  const int total=ListView_GetItemCount(phrase_list);
  FitLastColumn();
  if(total){
    top=std::clamp(top,0,total-1);
    RECT row{};
    if(ListView_GetItemRect(phrase_list,0,&row,LVIR_BOUNDS))
      ListView_Scroll(phrase_list,0,(top-ListView_GetTopIndex(phrase_list))*(row.bottom-row.top));
    if(selection>=0&&selection<total)ListView_SetItemState(phrase_list,selection,
        LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  }
  InvalidateRect(phrase_list,nullptr,TRUE);
  EnableWindow(GetDlgItem(window,DeletePhrase),selection>=0&&!editing);
  ShowWindow(phrase_list,page==2&&total?SW_SHOW:SW_HIDE);
  InvalidateRect(window,nullptr,FALSE);
}
void FilterPhrases(int top,const std::optional<LearnedPhrase>& selection={}){
  const auto search=Fold(Trim(WindowText(phrase_search)));
  const auto filter=SendMessageW(source_filter,CB_GETCURSEL,0,0);
  const auto sort=SendMessageW(phrase_sort,CB_GETCURSEL,0,0);
  matches.clear();
  for(size_t i=0;i<phrases.size();++i){
    const auto& row=phrases[i];
    if((filter==1&&!row.value.manual)||(filter==2&&row.value.manual)||
        row.searchable.find(search)==std::wstring::npos)continue;
    matches.push_back(i);
  }
  if(sort>0)std::stable_sort(matches.begin(),matches.end(),[&](size_t a,size_t b){
    const auto& x=phrases[a].cells[size_t(sort-1)];
    const auto& y=phrases[b].cells[size_t(sort-1)];
    return CompareStringEx(LOCALE_NAME_USER_DEFAULT,NORM_IGNORECASE,x.c_str(),-1,y.c_str(),-1,nullptr,nullptr,0)==CSTR_LESS_THAN;
  });
  detail_index=expanded?MatchIndex(*expanded):-1;
  if(expanded&&detail_index<0){expanded.reset();editing=false;BlockFilters(false);}
  StackRows(top,selection?ItemIndex(MatchIndex(*selection)):-1);
  PlaceDetail();
}
void FinishPhraseLoad(){
  if(!phrase_load.valid()||phrase_load.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
  KillTimer(window,LoadTimer);
  if(reload_requested){
    reload_requested=false;
    try{phrase_load.get();}catch(...){}
    ReadPhrases();return;
  }
  std::optional<LearnedPhrase> keep;
  if(auto selected=SelectedPhrase())keep=*selected;
  const int top=ListView_GetTopIndex(phrase_list);
  try {
    auto values=phrase_load.get();
    std::stable_sort(values.begin(),values.end(),[](const auto& a,const auto& b){
      if(a.manual!=b.manual)return a.manual>b.manual;
      return a.count!=b.count?a.count>b.count:a.order>b.order;
    });
    phrases.clear();phrases.reserve(values.size());
    for(auto& value:values){
      PhraseRow row;
      row.cells={Wide(value.text),Wide(value.code),ime::kSchemaShortLabels[value.schema],
          value.manual?L"常用句":std::to_wstring(value.count)+L" 次"};
      row.searchable=Fold(row.cells[0]+L" "+row.cells[1]+L" "+ime::kSchemaLabels[value.schema]);
      row.value=std::move(value);phrases.push_back(std::move(row));
    }
    loaded_phrases=true;
  }catch(...){learning_error=true;}
  if(status==L"正在刷新本地词句"){if(learning_error)Fail(L"暂时无法读取本地词句，原文件已保留，可刷新重试。");else status=L"已刷新本地词句";}
  if(edit_result){
    auto key=*edit_result;edit_result.reset();
    FilterPhrases(return_top,key);
    if(!learning_error&&MatchIndex(key)<0)status=L"已保存。词句已不匹配当前搜索条件。";
    if(page==2)SetFocus(matches.empty()?phrase_search:phrase_list);
  }else FilterPhrases(top,keep);
  Sync();
}
void BlockFilters(bool block){
  for(auto h:{phrase_search,source_filter,phrase_sort,GetDlgItem(window,AddPhrase),GetDlgItem(window,DeletePhrase),
      GetDlgItem(window,ClearPhrases),GetDlgItem(window,RefreshPhrases)})EnableWindow(h,!block);
}
void DetailMode(bool edit){
  editing=edit;
  SetWindowTextW(edit_action,edit?L"保存词句":L"编辑词句");
  SetWindowTextW(edit_cancel,edit?L"取消":L"收起");
  EnableWindow(edit_schema,edit);EnableWindow(edit_code,edit);EnableWindow(edit_text,edit);
  BlockFilters(edit);
  SetWindowTextW(edit_feedback,edit?(expanded->manual?L"修改内容或编码后保存":L"编辑后仍归为自动学习"):L"词句已加密保存在本机");
  // Explain why search, add and delete are unavailable while editing.
  static constexpr wchar_t hint[]=L"正在编辑词句。保存或取消后，可继续搜索、添加和删除。";
  if(edit)status=hint;else if(status==hint)status.clear();
  SetWindowTextW(status_window,status.c_str());
  InvalidateRect(phrase_canvas,nullptr,FALSE);
  if(edit){SetFocus(edit_text);SendMessageW(edit_text,EM_SETSEL,0,-1);}
}
bool DetailChanged(){
  if(!expanded||!editing)return false;
  return uint32_t(SendMessageW(edit_schema,CB_GETCURSEL,0,0))!=expanded->schema||
      Utf8(Fold(WindowText(edit_code)))!=expanded->code||Utf8(WindowText(edit_text))!=expanded->text;
}
void LoadDetailValues(){
  SendMessageW(edit_schema,CB_SETCURSEL,expanded->schema,0);
  SetWindowTextW(edit_code,Wide(expanded->code).c_str());SetWindowTextW(edit_text,Wide(expanded->text).c_str());
}
void CloseDetail(bool focus){
  if(!expanded)return;
  const auto key=*expanded;
  if(editing)DetailMode(false);
  expanded.reset();detail_index=-1;editing=false;BlockFilters(false);reveal_at=0;
  StackRows(return_top,MatchIndex(key));PlaceDetail();
  if(focus&&page==2)SetFocus(matches.empty()?phrase_search:phrase_list);
}
void OpenDetail(int item,bool keyboard){
  const int index=DataIndex(item);
  if(index<0)return;
  if(editing||saving_phrase){
    if(!saving_phrase)SetWindowTextW(edit_feedback,L"请先保存或取消当前编辑");
    return;
  }
  const auto key=phrases[matches[size_t(index)]].value;
  if(expanded&&SamePhrase(*expanded,key)){CloseDetail(true);return;}
  if(!expanded)return_top=ListView_GetTopIndex(phrase_list);
  expanded=key;detail_index=index;
  StackRows(ListView_GetTopIndex(phrase_list),index);
  ListView_EnsureVisible(phrase_list,index+DetailRows,FALSE);
  ListView_EnsureVisible(phrase_list,index,FALSE);
  LoadDetailValues();DetailMode(false);EnableWindow(GetDlgItem(window,DeletePhrase),TRUE);
  BOOL animated=FALSE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animated,0);
  RevealDetail(animated!=FALSE);
  if(keyboard)SetFocus(edit_action);
}
void RevealDetail(bool animated){
  reveal_at=animated?GetTickCount64():0;
  if(reveal_at)SetTimer(window,DetailTimer,16,nullptr);
  else KillTimer(window,DetailTimer);
  PlaceDetail();
}
void PlaceDetail(){
  RECT item{},last{},client{};
  GetClientRect(phrase_list,&client);
  const HWND header=ListView_GetHeader(phrase_list);
  RECT head{};if(header)GetClientRect(header,&head);
  const HWND focus=GetFocus();
  // The panel follows its rows while scrolling. Parts outside the list's
  // visible rows are clipped, so it never covers the header or the page.
  const bool placed=page==2&&detail_index>=0&&ListView_GetItemRect(phrase_list,detail_index+1,&item,LVIR_BOUNDS)&&
      ListView_GetItemRect(phrase_list,detail_index+DetailRows,&last,LVIR_BOUNDS)&&
      last.bottom>head.bottom&&item.top<client.bottom;
  auto hide=[&]{
    if(page==2&&std::find(detail_controls.begin(),detail_controls.end(),focus)!=detail_controls.end())SetFocus(phrase_list);
    for(auto h:detail_controls)ShowWindow(h,SW_HIDE);
    ShowWindow(phrase_canvas,SW_HIDE);
  };
  if(!placed){hide();return;}
  RECT visible{0,head.bottom,client.right,client.bottom};
  MapWindowPoints(phrase_list,window,reinterpret_cast<POINT*>(&visible),2);
  POINT origin{0,item.top};MapWindowPoints(phrase_list,window,&origin,1);
  const int width=client.right;
  HWND above=HWND_TOP;
  auto put=[&](HWND h,int l,int t,int r,int b){
    SendMessageW(h,WM_SETFONT,reinterpret_cast<WPARAM>(h==edit_feedback?caption:body),FALSE);
    RECT bounds{origin.x+l,origin.y+D(t),origin.x+std::max(l+1,r),origin.y+D(b)};
    // Combo boxes reserve their drop-down height; clip only the field itself.
    RECT field=bounds;if(h==edit_schema)field.bottom=field.top+D(32);
    RECT shown{};
    if(!IntersectRect(&shown,&field,&visible)){
      if(focus==h)SetFocus(phrase_list);
      ShowWindow(h,SW_HIDE);return;
    }
    // Siblings keep reading order in Z order; the canvas stays underneath.
    SetWindowPos(h,above,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    above=h;
    HRGN region=nullptr;
    if(!EqualRect(&shown,&field)){
      OffsetRect(&shown,-bounds.left,-bounds.top);
      region=CreateRectRgnIndirect(&shown);
    }
    SetWindowRgn(h,region,TRUE); // The window owns the region afterwards.
  };
  // Reading order (keyboard order is set explicitly by the page's Tab handler).
  // Text boxes sit inside the rounded frames DrawDetailFrames paints.
  put(scheme_name,D(16),8,D(88),40);put(edit_schema,D(96),8,D(284),190);
  put(code_name,D(304),8,D(376),40);put(edit_code,D(394),14,width-D(26),34);
  put(text_name,D(16),52,D(88),84);put(edit_text,D(106),58,width-D(26),78);
  put(edit_feedback,D(16),104,width-D(216),144);
  put(edit_cancel,width-D(204),108,width-D(116),140);
  put(edit_action,width-D(108),108,width-D(16),140);
  put(phrase_canvas,0,0,width,160);
}
void DrawDetailFrames(HDC dc,const RECT& canvas,const Palette& p){
  auto frame=[&](HWND edit,RECT r){
    const bool enabled=IsWindowEnabled(edit)!=FALSE,focus=GetFocus()==edit;
    Rounded(dc,r,D(6),p.background,focus?p.accent:enabled?p.border:p.line);
  };
  frame(edit_code,{D(384),D(8),canvas.right-D(16),D(40)});
  frame(edit_text,{D(96),D(52),canvas.right-D(16),D(84)});
}
// The last column fills the client width (which excludes a visible scroll
// bar), so a selected row's highlight reaches the right edge.
void FitLastColumn(){
  // The scroll bar may not be shown yet right after the item count changes,
  // so reserve its width from the row count instead of the client rect.
  RECT bounds{};GetWindowRect(phrase_list,&bounds);
  const bool scrolls=ListView_GetItemCount(phrase_list)>ListView_GetCountPerPage(phrase_list);
  const int width=int(bounds.right-bounds.left)-(scrolls?GetSystemMetricsForDpi(SM_CXVSCROLL,dpi):0);
  int used=0;for(int i=0;i<3;++i)used+=ListView_GetColumnWidth(phrase_list,i);
  ListView_SetColumnWidth(phrase_list,3,std::max(int(D(72)),width-used));
}
RECT SearchFrame()const{return R(212,164,520,196);}
// Sort choice ↔ column: 按常用 = 次数 (3), 按词句 = 词语 (0), 按编码 = 编码 (1).
int SortColumn()const{
  switch(SendMessageW(phrase_sort,CB_GETCURSEL,0,0)){case 1:return 0;case 2:return 1;default:return 3;}
}
void SortByColumn(int column){
  const int choice=column==0?1:column==1?2:column==3?0:-1;
  if(choice<0||editing||choice==SendMessageW(phrase_sort,CB_GETCURSEL,0,0))return;
  SendMessageW(phrase_sort,CB_SETCURSEL,choice,0);
  CloseDetail(false);FilterPhrases(0);
  InvalidateRect(ListView_GetHeader(phrase_list),nullptr,FALSE);
}
LRESULT DrawHeader(NMCUSTOMDRAW& draw){
  if(draw.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW|CDRF_NOTIFYPOSTPAINT;
  const auto p=Palette::Get(Dark());
  if(draw.dwDrawStage==CDDS_ITEMPREPAINT){
    Fill(draw.hdc,draw.rc,p.background);
    wchar_t text[64]{};HDITEMW item{};item.mask=HDI_TEXT;item.pszText=text;item.cchTextMax=int(std::size(text));
    Header_GetItem(draw.hdr.hwndFrom,int(draw.dwItemSpec),&item);
    // Sortable columns show the active order; clicking one sorts by it.
    const int column=int(draw.dwItemSpec),sorted=SortColumn();
    std::wstring shown=text;if(column==sorted)shown+=column==3?L" ↓":L" ↑";
    RECT label=draw.rc;label.left+=D(8);label.right-=D(8);
    Label(draw.hdc,shown.c_str(),label,caption,column==sorted?p.text:p.muted);
    return CDRF_SKIPDEFAULT;
  }
  if(draw.dwDrawStage==CDDS_POSTPAINT){
    RECT r{};GetClientRect(draw.hdr.hwndFrom,&r);r.top=r.bottom-1;Fill(draw.hdc,r,p.line);
  }
  return CDRF_DODEFAULT;
}
LRESULT DrawRow(NMLVCUSTOMDRAW& draw){
  const auto p=Palette::Get(Dark());
  switch(draw.nmcd.dwDrawStage){
    case CDDS_PREPAINT:return CDRF_NOTIFYITEMDRAW|CDRF_NOTIFYPOSTPAINT;
    case CDDS_ITEMPREPAINT:{
      const int item=int(draw.nmcd.dwItemSpec);
      const bool selected=(ListView_GetItemState(phrase_list,item,LVIS_SELECTED)&LVIS_SELECTED)!=0;
      // Draw the brand selection instead of the system grey highlight.
      draw.nmcd.uItemState&=~(CDIS_SELECTED|CDIS_FOCUS|CDIS_HOT);
      draw.clrTextBk=selected?p.selection:p.background;
      draw.clrText=selected?p.selection_text:p.text;
      return CDRF_NEWFONT|CDRF_NOTIFYPOSTPAINT;
    }
    case CDDS_ITEMPOSTPAINT:{
      const int item=int(draw.nmcd.dwItemSpec);
      if((ListView_GetItemState(phrase_list,item,LVIS_SELECTED)&LVIS_SELECTED)&&GetFocus()==phrase_list){
        RECT r{};ListView_GetItemRect(phrase_list,item,&r,LVIR_BOUNDS);r.right=r.left+D(3);Fill(draw.nmcd.hdc,r,p.accent);
      }
      return CDRF_DODEFAULT;
    }
    case CDDS_POSTPAINT:{
      // Empty space below the last row: hide the theme's column dividers.
      RECT client{},head{},last{};GetClientRect(phrase_list,&client);
      if(auto header=ListView_GetHeader(phrase_list))GetWindowRect(header,&head),MapWindowPoints(nullptr,phrase_list,reinterpret_cast<POINT*>(&head),2);
      int top=head.bottom;
      const int count=ListView_GetItemCount(phrase_list);
      if(count&&ListView_GetItemRect(phrase_list,count-1,&last,LVIR_BOUNDS))top=std::max(top,int(last.bottom));
      if(top<client.bottom)Fill(draw.nmcd.hdc,{0,top,client.right,client.bottom},p.background);
      return CDRF_DODEFAULT;
    }
  }
  return CDRF_DODEFAULT;
}
void SavePhrase(){
  if(!expanded||!editing||saving_phrase)return;
  auto target=*expanded;
  target.schema=uint32_t(SendMessageW(edit_schema,CB_GETCURSEL,0,0));
  target.code=Utf8(Fold(WindowText(edit_code)));target.text=Utf8(WindowText(edit_text));
  const auto original=*expanded;
  edit_result=target;saving_phrase=true;
  for(auto h:{edit_schema,edit_code,edit_text,edit_cancel,edit_action})EnableWindow(h,FALSE);
  SetWindowTextW(edit_feedback,L"正在保存词句…");
  phrase_save=std::async(std::launch::async,[root=UserRoot(),original,target]{
    return LocalLearning(root).Edit(original,target);
  });
  SetTimer(window,SaveTimer,32,nullptr);
}
void FinishPhraseSave(){
  if(!phrase_save.valid()||phrase_save.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
  KillTimer(window,SaveTimer);const auto result=phrase_save.get();saving_phrase=false;
  for(auto h:{edit_schema,edit_code,edit_text,edit_cancel,edit_action})EnableWindow(h,TRUE);
  if(result==PhraseEditResult::saved){
    CloseDetail(true);status=L"词句已保存";Sync();ReadPhrases();return;
  }
  edit_result.reset();
  const wchar_t* message=result==PhraseEditResult::invalid?L"请检查词句长度与方案编码":
      result==PhraseEditResult::duplicate?L"已有相同方案、编码和词句":
      result==PhraseEditResult::missing?L"原条目有变动。请取消并刷新":
      L"保存失败，内容已保留。可重试";
  SetWindowTextW(edit_feedback,message);if(page==2&&IsWindowVisible(edit_text))SetFocus(edit_text);
}
LRESULT PhraseNotice(NMHDR* h){
  if(h->code==LVN_GETDISPINFOW){
    auto& item=reinterpret_cast<NMLVDISPINFOW*>(h)->item;
    const int i=DataIndex(item.iItem);
    if((item.mask&LVIF_TEXT)&&item.pszText&&item.cchTextMax>0){
      const auto* text=i>=0&&item.iSubItem<4?phrases[matches[size_t(i)]].cells[size_t(item.iSubItem)].c_str():L"";
      wcsncpy_s(item.pszText,size_t(item.cchTextMax),text,_TRUNCATE);
    }
  }else if(h->code==LVN_COLUMNCLICK){
    SortByColumn(reinterpret_cast<NMLISTVIEW*>(h)->iSubItem);
  }else if(h->code==NM_CLICK){
    OpenDetail(reinterpret_cast<NMITEMACTIVATE*>(h)->iItem,false);
  }else if(h->code==NM_CUSTOMDRAW){
    return DrawRow(*reinterpret_cast<NMLVCUSTOMDRAW*>(h));
  }else if(h->code==NM_SETFOCUS||h->code==NM_KILLFOCUS){
    InvalidateRect(phrase_list,nullptr,FALSE);
  }else if(h->code==LVN_ITEMCHANGED){
    EnableWindow(GetDlgItem(window,DeletePhrase),SelectedPhrase()&&!editing);
  }
  return 0;
}
#ifdef YANVY_SETTINGS_PREVIEW_DATA
#include "phrase_overview_fixture.hpp"
#endif
