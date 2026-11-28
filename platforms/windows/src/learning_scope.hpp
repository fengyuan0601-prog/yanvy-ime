// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "edit_session.hpp"
#include <inputscope.h>

namespace yanvy {
// Windows SDK inputscope.h GUID. Some MinGW uuid archives omit it.
inline constexpr GUID kInputScopeProperty{0x1713dd5a,0x68e7,0x4a5b,{0x9a,0xf6,0x59,0x2a,0x59,0x5c,0x77,0x8d}};
enum class LearningScope { Unavailable, Ordinary, Restricted };

inline bool LearnableScope(InputScope scope) {
  return scope == IS_DEFAULT || scope == IS_TEXT || scope == IS_CHAT ||
         scope == IS_CHAT_WITHOUT_EMOJI || scope == IS_CHINESE_HALFWIDTH ||
         scope == IS_CHINESE_FULLWIDTH || scope == IS_NATIVE_SCRIPT;
}

inline bool PasswordEdit(HWND window) {
  if (!window || !(GetWindowLongPtrW(window, GWL_STYLE) & ES_PASSWORD)) return false;
  wchar_t name[32]{};
  GetClassNameW(window, name, int(std::size(name)));
  return _wcsicmp(name, L"Edit") == 0 || _wcsnicmp(name, L"RichEdit", 8) == 0;
}

// Inspect only field metadata, under the same edit lock used to apply the
// result. The range identifies the current field. Its contents are never read.
inline LearningScope ReadLearningScope(ITfContext* context, TfEditCookie cookie) {
  if (!context) return LearningScope::Unavailable;
  if (PasswordEdit(GetFocus())) return LearningScope::Restricted;
  Microsoft::WRL::ComPtr<ITfReadOnlyProperty> property;
  if (FAILED(context->GetAppProperty(kInputScopeProperty, &property)) || !property)
    return LearningScope::Unavailable;

  TF_SELECTION selection{};
  ULONG fetched = 0;
  if (FAILED(context->GetSelection(cookie, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) ||
      !fetched || !selection.range) return LearningScope::Unavailable;
  Microsoft::WRL::ComPtr<ITfRange> range;
  range.Attach(selection.range);
  VARIANT value;
  VariantInit(&value);
  struct ClearValue { VARIANT& value; ~ClearValue() { VariantClear(&value); } } cleanup{value};
  const HRESULT value_result = property->GetValue(cookie, range.Get(), &value);
  if (FAILED(value_result)) return LearningScope::Unavailable;
  if (value.vt == VT_EMPTY) {
    // S_FALSE can also describe a range crossing different field scopes.
    BOOL empty = FALSE;
    return value_result == S_OK || (SUCCEEDED(range->IsEmpty(cookie, &empty)) && empty)
        ? LearningScope::Ordinary : LearningScope::Unavailable;
  }
  if (value.vt != VT_UNKNOWN || !value.punkVal) return LearningScope::Unavailable;
  Microsoft::WRL::ComPtr<ITfInputScope> input;
  if (FAILED(value.punkVal->QueryInterface(IID_PPV_ARGS(&input)))) return LearningScope::Unavailable;

  InputScope* scopes = nullptr;
  UINT count = 0;
  const HRESULT result = input->GetInputScopes(&scopes, &count);
  struct FreeScopes { InputScope* value; ~FreeScopes() { CoTaskMemFree(value); } } free{scopes};
  if (FAILED(result) || !scopes || !count || count > 64) return LearningScope::Unavailable;
  for (UINT i=0; i<count; ++i)
    if (!LearnableScope(scopes[i])) return LearningScope::Restricted;
  return LearningScope::Ordinary;
}
}
