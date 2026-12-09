// SPDX-License-Identifier: BSD-3-Clause
#include "candidate.hpp"
#include <windowsx.h>
#include <dwmapi.h>
#include <oleacc.h>

namespace yanvy {
namespace {
// Declared locally so the TSF module needs no extra import library.
constexpr CLSID kAccPropServices{0xb5f8350b,0x0548,0x48b1,{0xa6,0xee,0x88,0xbd,0x00,0xb4,0xa5,0xe7}};
constexpr IID kIAccPropServices{0x6e26e776,0x04f0,0x495d,{0x80,0xe4,0x33,0x30,0x35,0x2e,0x31,0x69}};
constexpr GUID kLiveSetting{0xc12bcd8e,0x2a8e,0x4950,{0x8a,0xe7,0x36,0x25,0x11,0x1d,0x58,0xeb}};
constexpr DWORD kLiveRegionChanged=0x8019; // EVENT_OBJECT_LIVEREGIONCHANGED
// The popup never takes focus, so screen readers learn about it as a polite
// live region whose name is the current code and candidate list.
void MarkLiveRegion(HWND window){
  IAccPropServices* services=nullptr;
  if(FAILED(CoCreateInstance(kAccPropServices,nullptr,CLSCTX_INPROC_SERVER,kIAccPropServices,reinterpret_cast<void**>(&services)))||!services)return;
  VARIANT polite{};polite.vt=VT_I4;polite.lVal=1;
  services->SetHwndProp(window,DWORD(OBJID_CLIENT),CHILDID_SELF,kLiveSetting,polite);
  services->Release();
}
}
CandidateWindow::~CandidateWindow(){
  if(window_)DestroyWindow(window_);
  if(module_)UnregisterClassW(L"YANVY.Candidates.rc3",module_);
}
void CandidateWindow::Hide(){
  hover_=-1;
  // The spoken name holds typed text only while the popup is visible.
  if(window_){KillTimer(window_,1);ShowWindow(window_,SW_HIDE);SetWindowTextW(window_,L"言舟候选");}
}
void CandidateWindow::Update(HINSTANCE module,Appearance appearance,const Response& state,
    uint32_t schema,bool ascii,RECT caret,bool transient,std::function<void(int)> select,std::function<void()> configure){
  state_=state;SecureZeroMemory(state_.commit,sizeof(state_.commit));
  schema_=schema;ascii_=ascii;caret_=caret;appearance_=appearance;select_=std::move(select);configure_=std::move(configure);hover_=-1;
  if(!transient&&!state.input[0]&&!state.preedit[0]){Hide();return;}
  if(!window_){
    module_=module;
    WNDCLASSW wc{};wc.hInstance=module;wc.lpfnWndProc=Proc;wc.lpszClassName=L"YANVY.Candidates.rc3";
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.style=CS_DROPSHADOW;RegisterClassW(&wc);
    auto old=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    window_=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,wc.lpszClassName,L"言舟候选",
        WS_POPUP,caret.left,caret.bottom,280,240,nullptr,nullptr,module,this);
    SetThreadDpiAwarenessContext(old);
    if(window_)MarkLiveRegion(window_);
  }
  if(!window_)return;
  Place(GetDpiForWindow(window_));
  KillTimer(window_,1);
  if(transient)SetTimer(window_,1,1400,nullptr);
}
void CandidateWindow::Place(UINT dpi){
  if(!window_)return;
  auto old_dpi=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  auto icon=static_cast<HICON>(LoadImageW(module_,MAKEINTRESOURCEW(1),IMAGE_ICON,MulDiv(16,int(dpi),96),MulDiv(16,int(dpi),96),LR_SHARED));
  view_.Set(state_,schema_,ascii_,appearance_,dpi,icon);
  MONITORINFO monitor{sizeof(monitor)};
  if(!GetMonitorInfoW(MonitorFromRect(&caret_,MONITOR_DEFAULTTONEAREST),&monitor))
    monitor.rcWork={0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
  HDC dc=GetDC(window_);SIZE size=view_.Measure(dc,int(monitor.rcWork.right-monitor.rcWork.left),int(monitor.rcWork.bottom-monitor.rcWork.top));ReleaseDC(window_,dc);
  int x=std::clamp<int>(caret_.left,monitor.rcWork.left,monitor.rcWork.right-size.cx);
  int gap=MulDiv(6,int(dpi),96),y=caret_.bottom+gap;
  if(y+size.cy>monitor.rcWork.bottom)y=caret_.top-size.cy-gap;
  y=std::clamp<int>(y,monitor.rcWork.top,std::max<int>(monitor.rcWork.top,monitor.rcWork.bottom-size.cy));
  BOOL dark=view_.Dark();DWORD corner=2;COLORREF border=Palette::Get(dark).border;
  DwmSetWindowAttribute(window_,static_cast<DWMWINDOWATTRIBUTE>(20),&dark,sizeof(dark));
  HRESULT rounded=DwmSetWindowAttribute(window_,static_cast<DWMWINDOWATTRIBUTE>(33),&corner,sizeof(corner));
  DwmSetWindowAttribute(window_,static_cast<DWMWINDOWATTRIBUTE>(34),&border,sizeof(border));
  SetWindowPos(window_,HWND_TOPMOST,x,y,size.cx,size.cy,SWP_NOACTIVATE|SWP_SHOWWINDOW);
  if(FAILED(rounded)){
    int radius=MulDiv(22,int(dpi),96);
    auto region=CreateRoundRectRgn(0,0,size.cx+1,size.cy+1,radius,radius);
    if(!SetWindowRgn(window_,region,TRUE))DeleteObject(region);
  }
  InvalidateRect(window_,nullptr,FALSE);
  const auto spoken=view_.AccessibleText();
  wchar_t current[1024]{};GetWindowTextW(window_,current,int(std::size(current)));
  if(spoken!=current){
    SetWindowTextW(window_,spoken.c_str());
    NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,window_,OBJID_CLIENT,CHILDID_SELF);
    NotifyWinEvent(kLiveRegionChanged,window_,OBJID_CLIENT,CHILDID_SELF);
  }
  SetThreadDpiAwarenessContext(old_dpi);
}
void CandidateWindow::Paint(){
  PAINTSTRUCT paint{};HDC target=BeginPaint(window_,&paint);RECT bounds{};GetClientRect(window_,&bounds);
  HDC buffer=CreateCompatibleDC(target);HBITMAP bitmap=CreateCompatibleBitmap(target,bounds.right,bounds.bottom);
  auto old=SelectObject(buffer,bitmap);
  Fill(buffer,bounds,Palette::Get(view_.Dark()).background);view_.Draw(buffer,bounds,hover_);
  BitBlt(target,0,0,bounds.right,bounds.bottom,buffer,0,0,SRCCOPY);
  SelectObject(buffer,old);DeleteObject(bitmap);DeleteDC(buffer);EndPaint(window_,&paint);
}
LRESULT CALLBACK CandidateWindow::Proc(HWND window,UINT message,WPARAM wp,LPARAM lp){
  auto self=reinterpret_cast<CandidateWindow*>(GetWindowLongPtrW(window,GWLP_USERDATA));
  if(message==WM_NCCREATE){self=static_cast<CandidateWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
  if(self){
    if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(message==WM_ERASEBKGND)return 1;
    if(message==WM_PAINT){self->Paint();return 0;}
    if(message==WM_TIMER){self->Hide();return 0;}
    if(message==WM_DPICHANGED){self->Place(HIWORD(wp));return 0;}
    if(message==WM_MOUSEMOVE||message==WM_LBUTTONUP){
      RECT bounds{};GetClientRect(window,&bounds);int index=self->view_.HitTest({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},bounds);
      bool schema=self->view_.HitSchema({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},bounds);
      // A callback can refresh this window and replace its stored callbacks.
      // Keep the invoked callable alive until it returns.
      if(message==WM_LBUTTONUP&&schema){auto action=self->configure_;if(action)action();return 0;}
      if(message==WM_LBUTTONUP){auto action=self->select_;if(index>=0&&action)action(index);return 0;}
      if(self->hover_!=index){self->hover_=index;InvalidateRect(window,nullptr,FALSE);}
      TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};TrackMouseEvent(&track);
      SetCursor(LoadCursorW(nullptr,index>=0||schema?IDC_HAND:IDC_ARROW));return 0;
    }
    if(message==WM_MOUSELEAVE){self->hover_=-1;InvalidateRect(window,nullptr,FALSE);return 0;}
  }
  return DefWindowProcW(window,message,wp,lp);
}
}
