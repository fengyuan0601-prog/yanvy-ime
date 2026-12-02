// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "msctf_compat.hpp"
#include <atomic>
#include <new>

namespace yanvy {
inline constexpr GUID kPreeditAttribute{0x03f218a9,0x04a8,0x48e2,{0x89,0x69,0x7c,0xc3,0x47,0x09,0x80,0x2f}};

template<class Interface,const IID* Identity>
class AttributeObject : public Interface {
  LONG refs_=1;
 protected:
  std::atomic<long>& objects_;
  explicit AttributeObject(std::atomic<long>& objects):objects_(objects){++objects_;}
  virtual ~AttributeObject(){--objects_;}
 public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** output) override {
    if(!output)return E_POINTER;
    *output=nullptr;
    if(id!=IID_IUnknown&&id!=*Identity)return E_NOINTERFACE;
    *output=static_cast<Interface*>(this);AddRef();return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override {return InterlockedIncrement(&refs_);}
  ULONG STDMETHODCALLTYPE Release() override {
    const auto refs=InterlockedDecrement(&refs_);
    if(!refs)delete this;
    return refs;
  }
};

class PreeditAttribute final : public AttributeObject<ITfDisplayAttributeInfo,&IID_ITfDisplayAttributeInfo> {
 public:
  explicit PreeditAttribute(std::atomic<long>& objects):AttributeObject(objects){}
  HRESULT STDMETHODCALLTYPE GetGUID(GUID* id) override {
    if(!id)return E_POINTER;
    *id=kPreeditAttribute;return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetDescription(BSTR* text) override {
    if(!text)return E_POINTER;
    *text=SysAllocString(L"言舟组合文本");return *text?S_OK:E_OUTOFMEMORY;
  }
  HRESULT STDMETHODCALLTYPE GetAttributeInfo(TF_DISPLAYATTRIBUTE* value) override {
    if(!value)return E_POINTER;
    *value={};
    value->crText.type=value->crBk.type=value->crLine.type=TF_CT_NONE;
    value->lsStyle=TF_LS_SOLID;
    value->bAttr=TF_ATTR_INPUT;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetAttributeInfo(const TF_DISPLAYATTRIBUTE*) override {return E_NOTIMPL;}
  HRESULT STDMETHODCALLTYPE Reset() override {return S_OK;}
};

class PreeditAttributes final : public AttributeObject<IEnumTfDisplayAttributeInfo,&IID_IEnumTfDisplayAttributeInfo> {
  bool used_;
 public:
  explicit PreeditAttributes(std::atomic<long>& objects,bool used=false):AttributeObject(objects),used_(used){}
  HRESULT STDMETHODCALLTYPE Clone(IEnumTfDisplayAttributeInfo** output) override {
    if(!output)return E_POINTER;
    *output=new(std::nothrow) PreeditAttributes(objects_,used_);return *output?S_OK:E_OUTOFMEMORY;
  }
  HRESULT STDMETHODCALLTYPE Next(ULONG count,ITfDisplayAttributeInfo** output,ULONG* fetched) override {
    if(fetched)*fetched=0;
    if(!count)return S_OK;
    if(!output||(count!=1&&!fetched))return E_POINTER;
    *output=nullptr;
    if(used_)return S_FALSE;
    *output=new(std::nothrow) PreeditAttribute(objects_);
    if(!*output)return E_OUTOFMEMORY;
    used_=true;if(fetched)*fetched=1;return count==1?S_OK:S_FALSE;
  }
  HRESULT STDMETHODCALLTYPE Reset() override {used_=false;return S_OK;}
  HRESULT STDMETHODCALLTYPE Skip(ULONG count) override {
    if(!count)return S_OK;
    const bool exact=!used_&&count==1;used_=true;return exact?S_OK:S_FALSE;
  }
};
}
