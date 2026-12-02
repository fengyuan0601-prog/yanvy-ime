// SPDX-License-Identifier: BSD-3-Clause
#include "candidate_view.hpp"

namespace yanvy {
CandidateView::~CandidateView(){ClearFonts();if(graphics_)Gdiplus::GdiplusShutdown(graphics_);}
void CandidateView::ClearFonts(){
  for(auto font:{primary_,strong_,caption_,small_})if(font)DeleteObject(font);
  primary_=strong_=caption_=small_=nullptr;
}
void CandidateView::CreateFonts(){
  ClearFonts();
  primary_=Font(D(font_size_));strong_=Font(D(font_size_),FW_SEMIBOLD);
  caption_=Font(D(13),FW_MEDIUM);small_=Font(D(11));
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
  return D(42)+(has_code_?D(font_size_+14):0)+D(5);
}
int CandidateView::Height() const {
  if(state_.count){
    int height=RowsTop()+D(35);
    for(uint32_t i=0;i<state_.count;++i)height+=row_heights_[i];
    return height;
  }
  return has_code_?RowsTop()+D(38):D(100);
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
      width=std::max<int>(width,std::min<int>(maximum_width,span.cx+D(32)));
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
  int name_x=left+D(14);
  if(icon_){DrawIconEx(dc,name_x,top+D(14),icon_,D(16),D(16),0,nullptr,DI_NORMAL);name_x+=D(23);}
  Label(dc,L"言舟",{name_x,top+D(9),name_x+D(60),top+D(35)},caption_,p.text);
  RECT mode{bounds.right-D(40),top+D(11),bounds.right-D(12),top+D(33)};
  Rounded(dc,mode,D(6),ascii_?p.chip:p.selection,ascii_?p.chip:p.selection);
  Label(dc,ascii_?L"英":L"中",mode,small_,ascii_?p.muted:p.accent,DT_CENTER);
  RECT schema_button{bounds.right-D(122),mode.top,mode.left-D(8),mode.bottom};
  Rounded(dc,schema_button,D(5),p.chip,p.chip);
  auto schema_text=std::wstring(ime::kSchemaShortLabels[schema_])+L" ⇄";
  Label(dc,schema_text.c_str(),schema_button,small_,p.accent,DT_CENTER);
  Fill(dc,{left+D(14),top+D(39),bounds.right-D(14),top+D(40)},p.line);
  if(has_code_){
    RECT code{left+D(15),top+D(39),bounds.right-D(15),top+RowsTop()-D(4)};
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
    Fill(dc,{left+D(14),y+D(7),bounds.right-D(14),y+D(8)},p.line);
    auto page=L"第 "+std::to_wstring(state_.page+1)+L" 页";
    Label(dc,page.c_str(),{left+D(15),y+D(10),left+D(85),bounds.bottom-D(4)},small_,p.muted);
    const bool select_again = (state_.ok & kSelectAgain) != 0;
    const auto hint = select_again ? L"候选已更新，请重新选择" :
        (!state_.last_page || state_.page) ? L"PgUp / PgDn 翻页" : L"空格确认 · 数字选词";
    Label(dc,hint,{left+D(80),y+D(10),bounds.right-D(15),bounds.bottom-D(4)},
          small_,select_again ? p.accent : p.muted,DT_RIGHT);
  }else if(has_code_){
    const wchar_t* hint=L"暂无候选 · Enter 提交编码";
    if(state_.ok&kSelectAgain)hint=L"个人候选已暂停 · 可继续编辑编码";
    if(state_.ok&kBrokerUnavailable)hint=L"引擎未就绪 · Enter 上屏编码 · Esc 取消";
    else if(state_.ok&kBrokerRecovering)hint=L"正在连接引擎 · Enter 上屏编码";
    Label(dc,hint,{left+D(15),y,bounds.right-D(15),bounds.bottom-D(6)},small_,p.muted);
  }else{
    Label(dc,L"Ctrl+Space  中英切换",{left+D(15),top+D(44),bounds.right-D(15),top+D(68)},small_,p.muted);
    Label(dc,L"Ctrl+Shift+F12  五笔 / 拼音",{left+D(15),top+D(67),bounds.right-D(15),bounds.bottom-D(9)},small_,p.muted);
  }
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
  return point.x>=bounds.right-D(122)&&point.x<bounds.right-D(48)&&point.y>=bounds.top+D(11)&&point.y<bounds.top+D(33);
}
}
