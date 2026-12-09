// SPDX-License-Identifier: BSD-3-Clause
#include "candidate_view.hpp"

namespace yanvy {
CandidateView::~CandidateView(){ClearFonts();if(graphics_)Gdiplus::GdiplusShutdown(graphics_);}
void CandidateView::ClearFonts(){
  for(auto font:{primary_,strong_,caption_,small_})if(font)DeleteObject(font);
  primary_=strong_=caption_=small_=nullptr;
}
// Status text follows Windows "Text size" up to 125 percent; candidate text
// already uses the size chosen in settings.
int CandidateView::T(int dip) const { return MulDiv(D(dip),std::min(TextScalePercent(),125),100); }
void CandidateView::CreateFonts(){
  ClearFonts();
  primary_=Font(D(font_size_));strong_=Font(D(font_size_),FW_SEMIBOLD);
  caption_=Font(T(13),FW_MEDIUM);small_=Font(T(11));
}
RECT CandidateView::ModeChip(RECT bounds) const {
  const int middle=bounds.top+HeaderHeight()/2;
  return {bounds.right-D(40),middle-D(11),bounds.right-D(12),middle+D(11)};
}
RECT CandidateView::SchemaChip(RECT bounds) const {
  const auto mode=ModeChip(bounds);
  return {bounds.right-D(122),mode.top,mode.left-D(8),mode.bottom};
}
void CandidateView::Set(const Response& state,uint32_t schema,bool ascii,Appearance appearance,UINT dpi,HICON icon){
  if(!graphics_){Gdiplus::GdiplusStartupInput options;Gdiplus::GdiplusStartup(&graphics_,&options,nullptr);}
  state_=state;SecureZeroMemory(state_.commit,sizeof(state_.commit));
  state_.count=std::min<uint32_t>(state_.count,10);
  schema_=schema<ime::kSchemaCount?schema:1;ascii_=ascii;dark_=IsDark(appearance);icon_=icon;
  has_code_=state.input[0]||state.preedit[0];
  int size=std::clamp(appearance.font_size,12,32);dpi=std::max<UINT>(dpi,96);
  if(dpi_!=dpi||font_size_!=size){
    dpi_=dpi;font_size_=size;CreateFonts();
  }
  for(auto& height:row_heights_)height=RowHeight();
}
int CandidateView::RowsTop() const {
  return HeaderHeight()+D(5);
}
int CandidateView::Height() const {
  if(state_.count){
    int height=RowsTop()+D(30);
    for(uint32_t i=0;i<state_.count;++i)height+=row_heights_[i];
    return height;
  }
  return has_code_?RowsTop()+D(32):D(96);
}
SIZE CandidateView::Measure(HDC dc,int maximum_width,int maximum_height){
  maximum_width=std::max(1,maximum_width);maximum_height=std::max(1,maximum_height);
  // Measure wrapped rows at the actual popup width. If the whole page is
  // taller than the work area, reduce the temporary display scale.
  int width=0;
  do {
    width=std::min(maximum_width,std::max(1,D(state_.count?264:302)));
    auto old=SelectObject(dc,strong_);
    for(uint32_t i=0;i<state_.count;++i){
      SIZE span{};GetTextExtentPoint32W(dc,state_.candidates[i],int(wcslen(state_.candidates[i])),&span);
      width=std::max<int>(width,std::min<int>(maximum_width,span.cx+D(76)));
    }
    if(has_code_){
      SIZE span{};const auto code=state_.preedit[0]?state_.preedit:state_.input;
      GetTextExtentPoint32W(dc,code,int(wcslen(code)),&span);
      // The code shares the header row with the two chips.
      width=std::max<int>(width,std::min<int>(maximum_width,span.cx+D(32)+D(122)));
    }
    width=std::min(width,std::max(1,D(540)));
    for(uint32_t i=0;i<state_.count;++i){
      RECT wrapped{0,0,std::max(1,width-D(64)),0};
      DrawTextW(dc,state_.candidates[i],-1,&wrapped,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
      row_heights_[i]=std::max(RowHeight(),int(wrapped.bottom)+D(10));
    }
    SelectObject(dc,old);
    if(Height()<=maximum_height||dpi_<=1)break;
    --dpi_;CreateFonts();
  }while(true);
  return {width,std::min(Height(),maximum_height)};
}
void CandidateView::Draw(HDC dc,RECT bounds,int hover){
  const auto p=Palette::Get(dark_);const int left=bounds.left,top=bounds.top;
  Rounded(dc,bounds,D(12),p.background,p.border);
  const int header=HeaderHeight();
  RECT mode=ModeChip(bounds);
  Rounded(dc,mode,D(6),ascii_?p.chip:p.selection,ascii_?p.chip:p.selection);
  Label(dc,ascii_?L"英":L"中",mode,small_,ascii_?p.muted:p.accent,DT_CENTER);
  RECT schema_button=SchemaChip(bounds);
  Rounded(dc,schema_button,D(5),p.chip,p.chip);
  auto schema_text=std::wstring(ime::kSchemaShortLabels[schema_])+L" ⇄";
  Label(dc,schema_text.c_str(),schema_button,small_,p.accent,DT_CENTER);
  Fill(dc,{left+D(14),top+header-D(1),bounds.right-D(14),top+header},p.line);
  if(!has_code_){
    // The brand appears only on the idle status popup (mode or scheme change).
    int name_x=left+D(14);
    if(icon_){DrawIconEx(dc,name_x,top+(header-D(16))/2,icon_,D(16),D(16),0,nullptr,DI_NORMAL);name_x+=D(23);}
    Label(dc,L"言舟",{name_x,top,schema_button.left-D(8),top+header},caption_,p.text);
  }else{
    RECT code{left+D(15),top,schema_button.left-D(10),top+header-D(1)};
    const auto text=state_.preedit[0]?state_.preedit:state_.input;
    std::wstring display=text;
    auto font=SelectObject(dc,primary_);SIZE span{};
    GetTextExtentPoint32W(dc,display.c_str(),int(display.size()),&span);
    if(span.cx>code.right-code.left){
      size_t first=0,last=display.size();
      while(first<last){
        const auto mid=first+(last-first)/2;
        const auto suffix=L"…"+display.substr(mid);
        GetTextExtentPoint32W(dc,suffix.c_str(),int(suffix.size()),&span);
        if(span.cx>code.right-code.left)first=mid+1;else last=mid;
      }
      if(first<display.size()&&display[first]>=0xdc00&&display[first]<=0xdfff)++first;
      display=L"…"+display.substr(first);
    }
    SelectObject(dc,font);
    Label(dc,display.c_str(),code,primary_,p.accent);
  }
  int y=top+RowsTop();
  for(uint32_t i=0;i<state_.count;++i){
    const bool selected=i==state_.highlighted;
    const int height=row_heights_[i];
    RECT row{left+D(8),y,bounds.right-D(8),y+height-D(2)};
    if(selected||int(i)==hover)Rounded(dc,row,D(7),selected?p.selection:p.hover,selected?p.selection:p.hover);
    RECT number{left+D(15),y+(RowHeight()-D(22))/2,left+D(37),y+(RowHeight()+D(22))/2};
    Rounded(dc,number,D(6),selected?p.accent:p.chip,selected?p.accent:p.chip);
    auto index=std::to_wstring((i+1)%10);
    Label(dc,index.c_str(),number,small_,selected?p.badge_text:p.muted,DT_CENTER);
    RECT text{left+D(47),y+D(4),bounds.right-D(17),y+height-D(4)};
    auto font=SelectObject(dc,selected?strong_:primary_);
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,selected?p.selection_text:p.text);
    DrawTextW(dc,state_.candidates[i],-1,&text,DT_WORDBREAK|DT_NOPREFIX);
    SelectObject(dc,font);
    y+=height;
  }
  if(state_.count){
    Fill(dc,{left+D(14),y+D(4),bounds.right-D(14),y+D(5)},p.line);
    auto page=L"第 "+std::to_wstring(state_.page+1)+L" 页";
    Label(dc,page.c_str(),{left+D(15),y+D(6),left+D(85),bounds.bottom-D(3)},small_,p.muted);
    const bool select_again = (state_.ok & kSelectAgain) != 0;
    const auto hint = select_again ? L"候选已更新，请重新选择" :
        (!state_.last_page || state_.page) ? L"PgUp / PgDn 翻页" : L"空格确认 · 数字选词";
    Label(dc,hint,{left+D(80),y+D(6),bounds.right-D(15),bounds.bottom-D(3)},
          small_,select_again ? p.accent : p.muted,DT_RIGHT);
  }else if(has_code_){
    const wchar_t* hint=L"暂无候选 · Enter 提交编码";
    if(state_.ok&kSelectAgain)hint=L"个人候选已暂停 · 可继续编辑编码";
    if(state_.ok&kBrokerUnavailable)hint=L"引擎未就绪 · Enter 上屏编码 · Esc 取消";
    else if(state_.ok&kBrokerRecovering)hint=L"正在连接引擎 · Enter 上屏编码";
    Label(dc,hint,{left+D(15),y,bounds.right-D(15),bounds.bottom-D(6)},small_,p.muted);
  }else{
    Label(dc,L"Ctrl+Space  中英切换",{left+D(15),top+header+D(4),bounds.right-D(15),top+header+D(28)},small_,p.muted);
    Label(dc,L"Ctrl+Shift+F12  五笔 / 拼音",{left+D(15),top+header+D(27),bounds.right-D(15),bounds.bottom-D(8)},small_,p.muted);
  }
}
std::wstring CandidateView::AccessibleText() const {
  // Read by screen readers through the popup's name (a polite live region).
  if(!has_code_)return std::wstring(L"言舟 ")+(ascii_?L"英文":L"中文")+L" "+ime::kSchemaLabels[schema_];
  std::wstring text=L"编码 ";text+=state_.preedit[0]?state_.preedit:state_.input;
  if(!state_.count)return text+L"，暂无候选";
  for(uint32_t i=0;i<state_.count;++i){
    text+=i==0?L"，":L"；";
    text+=std::to_wstring((i+1)%10)+L" "+state_.candidates[i];
    if(i==state_.highlighted)text+=L"（已选中）";
  }
  return text+L"，第 "+std::to_wstring(state_.page+1)+L" 页";
}
int CandidateView::HitTest(POINT point,RECT bounds) const {
  if(!PtInRect(&bounds,point))return -1;
  int y=point.y-bounds.top-RowsTop();
  if(point.x<bounds.left+D(8)||point.x>=bounds.right-D(8)||y<0)return -1;
  for(uint32_t index=0;index<state_.count;++index){
    if(y<row_heights_[index])return int(index);
    y-=row_heights_[index];
  }
  return -1;
}
bool CandidateView::HitSchema(POINT point,RECT bounds) const {
  const auto chip=SchemaChip(bounds);
  return PtInRect(&chip,point)!=FALSE;
}
}
