// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "common.hpp"
#include "file_lease.hpp"
#include <wincrypt.h>
#include <aclapi.h>
#include <algorithm>
#include <functional>
#include <set>
#include <stdexcept>
#include <tuple>

namespace yanvy {
inline bool LearningEnabled(const std::filesystem::path& root) {
  return GetPrivateProfileIntW(L"learning",L"enabled",0,(root/L"settings.ini").c_str())==1;
}
inline std::wstring LearningRevision(const std::filesystem::path& root){
  wchar_t value[64]{};GetPrivateProfileStringW(L"learning",L"change_id",L"",value,64,(root/L"settings.ini").c_str());return value;
}
struct LearnedPhrase {
  uint32_t schema=1,count=1;
  uint64_t order=0;
  bool manual=false;
  std::string code,text;
};
inline bool SamePhrase(const LearnedPhrase& a,const LearnedPhrase& b) {
  return a.schema==b.schema&&a.code==b.code&&a.text==b.text;
}
enum class PhraseEditResult { saved, invalid, missing, duplicate, unavailable };
// Data only. Never passed to Rime's configuration, scripts or user dictionary.
// The single encrypted snapshot contains no chronological input/keystroke log.
class LocalLearning {
 public:
  explicit LocalLearning(std::filesystem::path root):root_(std::move(root)){}
  // Serialize preference changes with queued writes. After a successful
  // pause, an in-flight confirmation cannot still publish a new snapshot.
  static bool UpdateSettings(const std::filesystem::path& root,const std::function<bool()>& update){
    try{Guard lock(root);return update();}catch(...){return false;}
  }
  std::filesystem::path Directory() const {return root_/L"local-learning";}
  std::filesystem::path File() const {return Directory()/L"phrases-v1.dat";}
  static bool Code(const std::string& code) {
    return !code.empty()&&code.size()<=160&&code.front()!='\''&&
      std::all_of(code.begin(),code.end(),[](unsigned char c){return (c>='a'&&c<='z')||c=='\''||c==';';});
  }
  static bool Text(const std::string& text,bool manual) {
    auto wide=Wide(text);if(wide.empty()||wide.size()>80)return false;
    size_t han=0;
    for(wchar_t c:wide){
      if(c<32||c==127||c==0x2028||c==0x2029)return false;
      if(c>=0x3400&&c<=0x9fff)++han;
      else if(!manual&&!((c>=0x3000&&c<=0x303f)||(c>=0xff01&&c<=0xff0f)||c==0xff1a||c==0xff1b||c==0xff1f))return false;
    }
    return manual||han>=2;
  }
  std::vector<LearnedPhrase> Entries() {Refresh();return entries_;}
  // The writer replaces the immutable snapshot atomically. The settings
  // overview can open it directly without waiting on the input engine.
  std::vector<LearnedPhrase> ReadForManagement() {
    // Return an independent snapshot while keeping this reader's cache valid.
    Load();return entries_;
  }
  PhraseEditResult Edit(const LearnedPhrase& original,const LearnedPhrase& replacement) {
    if(replacement.schema>=ime::kSchemaCount||!Code(replacement.code)||
        !Text(replacement.text,original.manual))return PhraseEditResult::invalid;
    const bool trigger_changed=original.schema!=replacement.schema||original.code!=replacement.code;
    if(trigger_changed&&replacement.schema==0&&(replacement.code.size()>4||
        replacement.code.find_first_not_of("abcdefghijklmnopqrstuvwxyz")!=std::string::npos))
      return PhraseEditResult::invalid;
    try {
      Guard lock(root_);Load();
      auto it=std::find_if(entries_.begin(),entries_.end(),[&](const auto& e){return SamePhrase(e,original);});
      if(it==entries_.end()||it->manual!=original.manual)return PhraseEditResult::missing;
      if(SamePhrase(*it,replacement))return PhraseEditResult::saved;
      if(std::any_of(entries_.begin(),entries_.end(),[&](const auto& e){return SamePhrase(e,replacement);}))
        return PhraseEditResult::duplicate;
      it->schema=replacement.schema;it->code=replacement.code;it->text=replacement.text;
      Save();return PhraseEditResult::saved;
    }catch(...){loaded_=false;entries_.clear();return PhraseEditResult::unavailable;}
  }
#ifdef YANVY_SETTINGS_PREVIEW_DATA
  bool SeedPreview(std::vector<LearnedPhrase> values) {
    return Transaction([&]{if(!entries_.empty())throw std::runtime_error("Preview is not empty.");
      entries_=std::move(values);});
  }
#endif
  std::vector<LearnedPhrase> Suggest(uint32_t schema,const std::string& code) {
    Refresh();std::vector<LearnedPhrase> found;
    for(const auto& e:entries_)if(e.schema==schema&&e.code==code)found.push_back(e);
    std::stable_sort(found.begin(),found.end(),[](const auto& a,const auto& b){
      if(a.manual!=b.manual)return a.manual>b.manual;
      return a.count!=b.count?a.count>b.count:a.order>b.order;
    });
    if(found.size()>8)found.resize(8);
    return found;
  }
  bool Remember(uint32_t schema,const std::string& code,const std::string& text,bool manual=false,const std::wstring* revision=nullptr) {
    if(schema>=ime::kSchemaCount||!Code(code)||!Text(text,manual))return false;
    if(manual&&schema==0&&(code.size()>4||code.find_first_not_of("abcdefghijklmnopqrstuvwxyz")!=std::string::npos))return false;
    return Transaction([&]{
      uint64_t newest=0;for(const auto& e:entries_)newest=std::max(newest,e.order);
      for(auto& e:entries_)if(e.schema==schema&&e.code==code&&e.text==text){
        e.count=std::min(1000000u,e.count+1);e.order=newest+1;e.manual=e.manual||manual;return;
      }
      if(entries_.size()>=5000){
        auto oldest=std::min_element(entries_.begin(),entries_.end(),[](const auto& a,const auto& b){return a.manual!=b.manual?!a.manual:a.order<b.order;});
        if(oldest->manual)throw std::runtime_error("Local phrase limit reached.");
        entries_.erase(oldest);
      }
      entries_.push_back({schema,1,newest+1,manual,code,text});
    },!manual,revision);
  }
  bool Remove(const LearnedPhrase& target) {
    return Transaction([&]{entries_.erase(std::remove_if(entries_.begin(),entries_.end(),[&](const auto& e){return e.schema==target.schema&&e.code==target.code&&e.text==target.text;}),entries_.end());});
  }
  bool Clear() {
    try{Guard lock(root_);CheckPath();
      if(!DeleteFileW(File().c_str())&&GetLastError()!=ERROR_FILE_NOT_FOUND&&GetLastError()!=ERROR_PATH_NOT_FOUND)return false;
      // A crash between writing and replacing can leave encrypted snapshots.
      // Remove only our exact GUID filenames; retain unrelated user files.
      std::error_code error;
      if(std::filesystem::is_directory(Directory(),error))for(const auto& entry:std::filesystem::directory_iterator(Directory())){
        const auto name=entry.path().filename().wstring();
        if(name.size()!=50||name.compare(0,8,L"pending-")!=0||name.compare(46,4,L".dat")!=0)continue;
        GUID guid{};const auto id=name.substr(8,38);if(FAILED(CLSIDFromString(id.c_str(),&guid)))continue;
        if(!PlainLocalPath(entry.path())||!entry.is_regular_file()||!DeleteFileW(entry.path().c_str()))return false;
      }
      if(error&&error!=std::errc::no_such_file_or_directory)return false;
      entries_.clear();loaded_=false;return true;
    }catch(...){return false;}
  }
 private:
  struct Guard {
    FileLease lease;
    explicit Guard(const std::filesystem::path& root,DWORD timeout=2000){
      if((root.empty()||!PlainLocalPath(root)||
          lease.Acquire(root/L"learning.lock",true,timeout)!=ERROR_SUCCESS)&&timeout)
        throw std::runtime_error("Cannot lock local learning.");
    }
  };
  void CheckPath()const{
    if(root_.empty()||!PlainLocalPath(File()))throw std::runtime_error("Invalid local learning path.");
  }
  static uint32_t Take(const std::vector<BYTE>& data,size_t& at){
    if(at+4>data.size())throw std::runtime_error("Invalid local learning data.");
    uint32_t value=0;for(int i=0;i<4;++i)value|=uint32_t(data[at++])<<(8*i);return value;
  }
  static void Put(std::vector<BYTE>& data,uint32_t value){for(int i=0;i<4;++i)data.push_back(BYTE(value>>(8*i)));}
  void Load(){
    CheckPath();entries_.clear();loaded_=false;
    HANDLE file=CreateFileW(File().c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE){if(GetLastError()==ERROR_FILE_NOT_FOUND||GetLastError()==ERROR_PATH_NOT_FOUND){stamp_={};loaded_=true;return;}throw std::runtime_error("Cannot read local learning.");}
    LARGE_INTEGER size{};BY_HANDLE_FILE_INFORMATION info{};std::vector<BYTE> cipher;DWORD read=0;
    bool ok=GetFileSizeEx(file,&size)&&size.QuadPart>0&&size.QuadPart<=4*1024*1024&&GetFileInformationByHandle(file,&info);
    if(ok){cipher.resize(size_t(size.QuadPart));ok=ReadFile(file,cipher.data(),DWORD(cipher.size()),&read,nullptr)&&read==cipher.size();}CloseHandle(file);
    if(!ok)throw std::runtime_error("Invalid local learning file.");
    DATA_BLOB in{DWORD(cipher.size()),cipher.data()},out{};
    if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))throw std::runtime_error("Cannot decrypt local learning.");
    struct Wipe{DATA_BLOB& blob;~Wipe(){SecureZeroMemory(blob.pbData,blob.cbData);LocalFree(blob.pbData);}} wipe{out};
    std::vector<BYTE> plain(out.pbData,out.pbData+out.cbData);
    struct VectorWipe{std::vector<BYTE>& v;~VectorWipe(){SecureZeroMemory(v.data(),v.size());}} vector_wipe{plain};
    size_t at=0;if(Take(plain,at)!=0x314c5659)throw std::runtime_error("Invalid local learning version.");
    uint32_t count=Take(plain,at);if(count>5000)throw std::runtime_error("Invalid local learning count.");
    std::vector<LearnedPhrase> values;std::set<std::tuple<uint32_t,std::string,std::string>> unique;
    for(uint32_t i=0;i<count;++i){
      LearnedPhrase e;e.schema=Take(plain,at);e.count=Take(plain,at);e.order=Take(plain,at);e.order|=uint64_t(Take(plain,at))<<32;
      uint32_t manual=Take(plain,at),code=Take(plain,at),text=Take(plain,at);
      if(e.schema>=ime::kSchemaCount||!e.count||e.count>1000000||manual>1||code>160||text>320||at+code+text>plain.size())throw std::runtime_error("Invalid local phrase.");
      e.manual=manual!=0;e.code.assign(reinterpret_cast<const char*>(plain.data()+at),code);at+=code;e.text.assign(reinterpret_cast<const char*>(plain.data()+at),text);at+=text;
      if(!Code(e.code)||!Text(e.text,e.manual)||!unique.emplace(e.schema,e.code,e.text).second)throw std::runtime_error("Invalid local phrase content.");
      values.push_back(std::move(e));
    }
    if(at!=plain.size())throw std::runtime_error("Invalid local learning tail.");
    entries_=std::move(values);stamp_=info.ftLastWriteTime;file_id_=(uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow;volume_=info.dwVolumeSerialNumber;loaded_=true;
  }
  void Refresh(){
    CheckPath();
    HANDLE file=CreateFileW(File().c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE){
      DWORD error=GetLastError();if(error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND)throw std::runtime_error("Cannot inspect local learning.");
      entries_.clear();stamp_={};loaded_=true;return;
    }
    BY_HANDLE_FILE_INFORMATION info{};bool ok=GetFileInformationByHandle(file,&info)!=FALSE;CloseHandle(file);
    if(!ok||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)))throw std::runtime_error("Invalid local learning snapshot.");
    const uint64_t id=(uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow;
    // Atomic replacements may have identical last-write times on fast disks.
    // File identity must participate or a running reader can keep stale words.
    if(!loaded_||id!=file_id_||volume_!=info.dwVolumeSerialNumber||CompareFileTime(&stamp_,&info.ftLastWriteTime)!=0){Guard lock(root_,0);if(lock.lease)Load();}
  }
  void Save(){
    CheckPath();std::error_code error;std::filesystem::create_directories(Directory(),error);if(error)throw std::runtime_error("Cannot create local learning directory.");
    // Protected DACL: the current account and SYSTEM, inherited by snapshots.
    PSECURITY_DESCRIPTOR sd=nullptr;const auto sddl=L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;"+UserSid()+L")";
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&sd,nullptr))throw std::runtime_error("Cannot protect local learning directory.");
    PACL acl=nullptr;BOOL present=FALSE,defaulted=FALSE;GetSecurityDescriptorDacl(sd,&present,&acl,&defaulted);
    DWORD result=SetNamedSecurityInfoW(const_cast<wchar_t*>(Directory().c_str()),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,nullptr,nullptr,acl,nullptr);LocalFree(sd);
    if(result!=ERROR_SUCCESS)throw std::runtime_error("Cannot set local learning permissions.");
    std::vector<BYTE> plain;Put(plain,0x314c5659);Put(plain,uint32_t(entries_.size()));
    for(const auto& e:entries_){Put(plain,e.schema);Put(plain,e.count);Put(plain,uint32_t(e.order));Put(plain,uint32_t(e.order>>32));Put(plain,e.manual?1:0);Put(plain,uint32_t(e.code.size()));Put(plain,uint32_t(e.text.size()));plain.insert(plain.end(),e.code.begin(),e.code.end());plain.insert(plain.end(),e.text.begin(),e.text.end());}
    DATA_BLOB in{DWORD(plain.size()),plain.data()},out{};
    BOOL encrypted=CryptProtectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);SecureZeroMemory(plain.data(),plain.size());
    if(!encrypted)throw std::runtime_error("Cannot encrypt local learning.");
    GUID guid{};wchar_t id[64]{};if(FAILED(CoCreateGuid(&guid))){LocalFree(out.pbData);throw std::runtime_error("Cannot prepare local learning snapshot.");}StringFromGUID2(guid,id,64);
    const auto temporary=Directory()/(std::wstring(L"pending-")+id+L".dat");
    HANDLE file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);DWORD written=0;
    bool ok=file!=INVALID_HANDLE_VALUE&&WriteFile(file,out.pbData,out.cbData,&written,nullptr)&&written==out.cbData&&FlushFileBuffers(file);
    if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
    LocalFree(out.pbData);
    if(ok)ok=MoveFileExW(temporary.c_str(),File().c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
    if(!ok){DeleteFileW(temporary.c_str());throw std::runtime_error("Cannot save local learning.");}loaded_=false;
  }
  bool Transaction(const std::function<void()>& update,bool require_enabled=false,const std::wstring* revision=nullptr){try{Guard lock(root_);if(require_enabled&&(!LearningEnabled(root_)||(revision&&*revision!=LearningRevision(root_))))return false;Load();update();Save();return true;}catch(...){loaded_=false;entries_.clear();return false;}}
  std::filesystem::path root_;std::vector<LearnedPhrase> entries_;FILETIME stamp_{};uint64_t file_id_=0;DWORD volume_=0;bool loaded_=false;
};
}
