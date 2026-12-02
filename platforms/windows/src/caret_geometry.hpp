// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
namespace yanvy {
// Never reuse a different document's caret when a query fails or is clipped.
inline void UpdateCaretExtent(RECT& caret,HRESULT result,const RECT& extent,BOOL clipped) {
  caret = {};
  if (SUCCEEDED(result) && !clipped && extent.right >= extent.left && extent.bottom > extent.top)
    caret = extent;
}
inline void PhysicalCaret(HWND host, RECT& caret) {
  if (!host || caret.bottom<=caret.top) return;
  POINT left{caret.left,caret.top}, right{caret.right,caret.bottom};
  if (LogicalToPhysicalPointForPerMonitorDPI(host,&left) && LogicalToPhysicalPointForPerMonitorDPI(host,&right))
    caret={left.x,left.y,right.x,right.y};
}
}
