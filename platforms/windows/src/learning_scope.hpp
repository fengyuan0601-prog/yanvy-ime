// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "edit_session.hpp"
#include <inputscope.h>

namespace yanvy {
// Windows SDK inputscope.h GUID; MinGW's uuid archive omits this symbol.
inline constexpr GUID kInputScopeProperty{0x1713dd5a,0x68e7,0x4a5b,{0x9a,0xf6,0x59,0x2a,0x59,0x5c,0x77,0x8d}};
inline bool LearnableScope(InputScope scope){
  // Everything not explicitly recognized as ordinary prose is excluded,
  // including passwords, PINs, private fields, logins, email and numbers.
  return scope==IS_DEFAULT||scope==IS_TEXT||scope==IS_CHAT||scope==IS_CHAT_WITHOUT_EMOJI||
    scope==IS_CHINESE_HALFWIDTH||scope==IS_CHINESE_FULLWIDTH||scope==IS_NATIVE_SCRIPT;
}
inline bool CanLearnInContext(IUnknown* service,ITfContext* context,TfClientId client){
  if(!service||!context)return false;
  bool allowed=false;EditSessionOrder order;
  auto edit=new(std::nothrow) EditSession(service,context,order,[&](TfEditCookie ec){
    Microsoft::WRL::ComPtr<ITfReadOnlyProperty> property;
    if(FAILED(context->GetAppProperty(kInputScopeProperty,&property))||!property)return E_FAIL;
    TF_SELECTION selection{};ULONG fetched=0;
    if(FAILED(context->GetSelection(ec,TF_DEFAULT_SELECTION,1,&selection,&fetched))||!fetched||!selection.range)return E_FAIL;
    Microsoft::WRL::ComPtr<ITfRange> range;range.Attach(selection.range);
    VARIANT value;VariantInit(&value);HRESULT result=property->GetValue(ec,range.Get(),&value);
    if(SUCCEEDED(result)){
      if(value.vt==VT_EMPTY)allowed=true; // TSF's ordinary default text scope.
      else if(value.vt==VT_UNKNOWN&&value.punkVal){
        Microsoft::WRL::ComPtr<ITfInputScope> scope;
        if(SUCCEEDED(value.punkVal->QueryInterface(IID_PPV_ARGS(&scope)))){
          InputScope* scopes=nullptr;UINT count=0;
          if(SUCCEEDED(scope->GetInputScopes(&scopes,&count))&&scopes&&count&&count<=64){
            allowed=true;for(UINT i=0;i<count;++i)allowed=allowed&&LearnableScope(scopes[i]);
          }
          CoTaskMemFree(scopes);
        }
      }
    }
    VariantClear(&value);return result;
  });
  if(!edit)return false;
  HRESULT outcome=E_FAIL;HRESULT request=context->RequestEditSession(client,edit,TF_ES_SYNC|TF_ES_READ,&outcome);
  const bool invoked=edit->Invoked();edit->Release();
  // Do not queue a read that could inspect a later field. Failed/unknown scope
  // only disables personalization for this key, never Chinese input itself.
  return SUCCEEDED(request)&&SUCCEEDED(outcome)&&invoked&&allowed;
}
}
