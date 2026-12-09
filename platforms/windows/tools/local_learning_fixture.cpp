// SPDX-License-Identifier: BSD-3-Clause
// Real engine + encrypted storage; synthetic data in an explicit isolated root.
#include "personalized_engine.hpp"
#include "learning_scope.hpp"
#include <fstream>
#include <iostream>
#include <thread>

namespace {
int checks=0;
void Check(bool ok,const char* label){if(!ok)throw std::runtime_error(label);++checks;std::cout<<"PASS "<<label<<"\n";}
std::string Read(const std::filesystem::path& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
void Enable(const std::filesystem::path& root,bool value){Check(WritePrivateProfileStringW(L"learning",L"enabled",value?L"1":L"0",(root/L"settings.ini").c_str()),"write isolated learning preference");}
}
int wmain(int argc,wchar_t** argv){
  try{
    if(argc==3&&std::wstring(argv[1])==L"--seed-ui"){
      const std::filesystem::path root=argv[2];if(!root.is_absolute()||std::filesystem::exists(root))return 2;std::filesystem::create_directories(root);Enable(root,true);
      yanvy::LocalLearning data(root);Check(data.Remember(1,"hytx",u8"收到，我会尽快处理。",true),"seed synthetic manual phrase");
      for(int i=0;i<6;++i)Check(data.Remember(1,"nihao",u8"您好"),"seed synthetic selected phrase");
      return 0;
    }
    if(argc!=4)return 2;
    const std::filesystem::path root=argv[1],shared=argv[2],profile=argv[3];
    if(!root.is_absolute()||std::filesystem::exists(root))return 2;
    std::filesystem::create_directories(root);
    yanvy::LocalLearning data(root);Check(!yanvy::LearningEnabled(root),"learning defaults off");
    Check(!data.Remember(1,"nihao",u8"您好"),"automatic learning needs saved consent");
    Check(!std::filesystem::exists(data.File()),"disabled learning creates no dictionary");
    Check(data.Clear(),"clearing an empty store succeeds");
    Enable(root,true);
    Check(!data.Remember(1,"password1",u8"您好"),"reject digit-bearing automatic code");
    Check(!data.Remember(1,"secret",u8"密码123456"),"reject numeric secrets");
    Check(!data.Remember(1,"email",u8"联系test@example.com"),"reject mixed email content");
    Check(!data.Remember(1,"x",u8"你"),"single automatic characters not retained");
    Check(data.Remember(1,"nihao",u8"您好"),"remember confirmed phrase");
    Check(data.Remember(1,"nihao",u8"您好"),"increment phrase frequency");
    auto learned=data.Suggest(1,"nihao");Check(learned.size()==1&&learned[0].count==2,"deduplicate and count selections");
    Check(data.Suggest(0,"nihao").empty(),"schemas do not share codes");
    Check(Read(data.File()).find(u8"您好")==std::string::npos&&Read(data.File()).find("nihao")==std::string::npos,"no plaintext phrase or code on disk");
    yanvy::LocalLearning reopened(root);Check(reopened.Suggest(1,"nihao")[0].count==2,"encrypted data survives restart");
    Check(reopened.Remember(1,"hytx",u8"收到，我会尽快处理。",true),"manual sentence and short code");
    Check(data.Suggest(1,"hytx").size()==1,"other instance sees atomic update");
    WIN32_FILE_ATTRIBUTE_DATA original{};GetFileAttributesExW(data.File().c_str(),GetFileExInfoStandard,&original);auto old_count=data.Suggest(1,"nihao")[0].count;
    Check(reopened.Remember(1,"nihao",u8"您好"),"replace snapshot with same-size phrase frequency update");
    HANDLE timestamp=CreateFileW(data.File().c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    Check(timestamp!=INVALID_HANDLE_VALUE&&SetFileTime(timestamp,nullptr,nullptr,&original.ftLastWriteTime),"restore exact native last-write timestamp");CloseHandle(timestamp);
    Check(data.Suggest(1,"nihao")[0].count==old_count+1,"identical timestamps cannot hide an atomic snapshot replacement");
    std::thread a([&]{yanvy::LocalLearning writer(root);for(int i=0;i<8;++i)if(!writer.Remember(1,"ceshi",u8"测试用语"))std::terminate();});
    std::thread b([&]{yanvy::LocalLearning writer(root);for(int i=0;i<8;++i)if(!writer.Remember(1,"ceshi",u8"测试用语"))std::terminate();});a.join();b.join();
    Check(data.Suggest(1,"ceshi")[0].count==16,"concurrent writers keep every selection");
    Check(data.Remove(data.Suggest(1,"ceshi")[0])&&data.Suggest(1,"ceshi").empty(),"remove one phrase without removing others");
    for(auto scope:{IS_PASSWORD,IS_PRIVATE,IS_NUMERIC_PIN,IS_NUMERIC_PASSWORD,IS_LOGINNAME,IS_EMAIL_SMTPEMAILADDRESS,IS_TELEPHONE_FULLTELEPHONENUMBER})Check(!yanvy::LearnableScope(scope),"sensitive input scope excluded");
    Check(yanvy::LearnableScope(IS_TEXT)&&!yanvy::LearnableScope(IS_DEFAULT),"explicit prose only, default scope excluded");
    Check(!data.Remember(0,"abcde",u8"测试词句",true),"manual Wubi code must fit four keys");
    {
      ime::Engine rime(shared.u8string(),profile.u8string());yanvy::PersonalizedEngine engine(rime,root);
      uint16_t receipt=0;
      auto press=[&](int key,uint32_t flags=yanvy::kLearningAllowed) {
        auto result=engine.Key(key,flags,++receipt);
        if(result.confirm_learning&&!engine.Confirm(receipt))throw std::runtime_error("valid receipt rejected");
        return std::move(result.state);
      };
      auto type=[&](const std::string& keys,uint32_t flags=yanvy::kLearningAllowed) {
        ime::Snapshot s;
        for(unsigned char c:keys)s=press(c,flags);
        return s;
      };
      engine.SelectSchema("pinyin_simp");
      auto manual=type("hytx",yanvy::kManualPhrasesAllowed);
      Check(!manual.candidates.empty()&&manual.candidates.front()==u8"收到，我会尽快处理。","known manual phrase usable in unspecified fields");
      Check(press(' ',yanvy::kManualPhrasesAllowed).commit==u8"收到，我会尽快处理。","manual phrase commits without learning permission");
      engine.Clear();auto restricted=type("hytx",0);
      Check(restricted.candidates.empty()||restricted.candidates.front()!=u8"收到，我会尽快处理。","restricted context never displays manual phrases");
      engine.Clear();auto unknown=type("nihao",yanvy::kManualPhrasesAllowed);
      Check(!unknown.candidates.empty()&&unknown.candidates.front()==u8"你好","unknown fields do not display automatically learned phrases");
      engine.Clear();
      auto s=type("nihao");Check(s.candidates.size()&&s.candidates[0]==u8"您好","learned phrase leads real pinyin candidates");
      auto raw=rime.CandidateSlice(0,200);std::set<std::string> seen(s.candidates.begin(),s.candidates.end());
      for(int i=0;i<150&&!s.last_page;++i){s=press(0xff56);seen.insert(s.candidates.begin(),s.candidates.end());}
      bool preserved=true;for(const auto& e:raw)preserved=preserved&&seen.count(e.text);Check(preserved,"personal paging preserves all raw candidates");
      engine.Clear();type("nihao");s=press('1');Check(s.commit==u8"您好"&&s.input.empty(),"numeric selection commits displayed personalized phrase");
      Check(engine.State().commit.empty(),"state requests never repeat a commit");
      engine.Clear();type("nihao");Check(data.Remember(1,"nihao",u8"你好",true),"external personal dictionary edit");
      s=press('1');Check(s.commit==u8"您好","background changes cannot remap a displayed choice");
      for(const auto& e:data.Entries())if(e.schema==1&&e.code=="nihao"&&e.text==u8"你好")data.Remove(e);
      engine.Clear();
      const auto before=type("nihao");
      auto fallback=engine.Key('1',0);
      Check(fallback.select_again&&fallback.state.handled&&fallback.state.commit.empty()&&
            fallback.state.input==before.input&&fallback.state.preedit==before.preedit&&
            fallback.state.candidates[0]==u8"你好","temporary scope failure preserves composition and shows fixed list");
      // This selection tests the replacement order only. Don't queue a
      // second learned phrase that could later occupy the raw candidate's row.
      Check(engine.Key('1',yanvy::kLearningAllowed).state.commit==u8"你好",
            "recovered scope does not remap the replacement list");
      engine.Clear();type("nihao");
      fallback=engine.Select(0,0);
      Check(fallback.select_again&&fallback.state.input==before.input&&fallback.state.commit.empty(),
            "stale personal mouse selection asks again without erasing code");
      Check(engine.Select(0,0).state.commit==u8"你好","mouse selection uses current fixed-page index");
      engine.Clear();type("nihao");
      Check(engine.Select(1,0).state.commit==u8"你好","visible fixed candidate keeps its identity on scope loss");
      engine.Clear();type("nihao");
      s=press(0xff08,0);
      Check(s.input=="niha"&&s.commit.empty(),"backspace edits the original code during scope failure");
      Check(press('o').candidates[0]==u8"您好","scope recovery can personalize the newly edited code");
      engine.Clear();type("nihao");press(0xff54);s=press(' ');Check(s.commit==u8"你好","arrow and space select displayed raw candidate");
      engine.Clear();s=type("hytx");Check(s.candidates.size()&&s.candidates[0]==u8"收到，我会尽快处理。","custom sentence offered for its code");
      s=press(' ');Check(s.commit==u8"收到，我会尽快处理。","custom sentence commits once");
      engine.Clear();type("nihao");
      WritePrivateProfileStringW(L"learning",L"change_id",L"synthetic-delete", (root/L"settings.ini").c_str());
      fallback=engine.Key(' ',yanvy::kLearningAllowed,++receipt);
      Check(fallback.select_again&&!fallback.confirm_learning&&fallback.state.input=="nihao"&&fallback.state.commit.empty(),
            "a changed dictionary revision cannot reuse a stale personal entry");
      engine.Clear();s=type("nihao",0);Check(s.candidates.size()&&s.candidates[0]==u8"你好","legacy or sensitive clients get fixed candidates");
      Check(engine.FlushLearning(),"background saves finish");auto frequency=data.Suggest(1,"nihao")[0].count;press('2',0);Check(data.Suggest(1,"nihao")[0].count==frequency,"unattested input cannot learn");
      Enable(root,false);engine.Clear();s=type("nihao");Check(s.candidates.size()&&s.candidates[0]==u8"你好","pause restores fixed ordering immediately");
      Enable(root,true);engine.Clear();type("wojintianyoukong");
      auto reply=engine.Key(' ',yanvy::kLearningAllowed,++receipt);
      Check(reply.confirm_learning&&!reply.state.commit.empty(),"real composed sentence offers a learning receipt");
      Check(engine.FlushLearning()&&data.Suggest(1,"wojintianyoukong").empty(),"unapplied sentence is not saved");
      Check(!engine.Confirm(uint16_t(receipt+1)),"different receipt cannot confirm a selection");
      Check(engine.Confirm(receipt)&&!engine.Confirm(receipt),"edit receipt is single use");
      Check(engine.FlushLearning(),"sentence save finishes off the key thread");
      Check(data.Suggest(1,"wojintianyoukong").size()==1,"real composed sentence is learned");
      engine.Clear();type("nihaoshijie");
      reply=engine.Select(1,yanvy::kLearningAllowed,++receipt);
      Check(!reply.confirm_learning&&reply.state.commit.empty()&&reply.state.candidates[0]==u8"世界",
            "partial pinyin selection leaves the remaining syllables editable");
      s=press(' ');
      Check(s.commit==u8"你好世界","partial selection and space commit exactly one complete sentence");
      engine.Clear();type("zhongguo");
      reply=engine.Key('?',yanvy::kLearningAllowed,++receipt);
      Check(reply.state.commit==u8"中国？"&&!reply.confirm_learning,"typed punctuation does not become part of a learned mapping");
      engine.Clear();s=type("nihao");Check(s.candidates.size()&&s.candidates[0]==u8"您好","personal phrase leads before punctuation");
      reply=engine.Key(',',yanvy::kLearningAllowed,++receipt);
      Check(reply.state.commit==u8"您好，"&&reply.state.input.empty()&&!reply.confirm_learning,
            "punctuation commits the highlighted personal phrase, not the fixed top candidate");
      engine.Clear();type("nihao");press(0xff54);
      reply=engine.Key('?',yanvy::kLearningAllowed,++receipt);
      Check(reply.state.commit==u8"你好？","punctuation commits a highlighted fixed row");
      engine.Clear();Check(data.Remember(0,"wqvb",u8"您好呀",true),"manual Wubi phrase for auto-commit");
      engine.SelectSchema("wubi86");s=type("wqvb");Check(s.candidates.size()&&s.candidates[0]==u8"您好呀","manual Wubi phrase leads");
      s=press('g');
      Check(s.commit==u8"您好呀"&&s.input=="g","Wubi fifth key commits the highlighted personal phrase");
      for(const auto& e:data.Entries())if(e.schema==0&&e.code=="wqvb"&&e.text==u8"您好呀")data.Remove(e);
      engine.Clear();engine.SelectSchema("pinyin_simp");
      engine.Clear();type("wojintianyoukong");
      reply=engine.Key(' ',yanvy::kLearningAllowed,++receipt);
      Check(reply.confirm_learning,"staged repeat from ordinary editing");
      engine.Clear();
      Check(!engine.Confirm(receipt)&&data.Suggest(1,"wojintianyoukong")[0].count==1,"focus clearing discards unacknowledged learning");
      engine.Clear();type("zhongguo");
      yanvy::FileLease held;Check(held.Acquire(root/L"learning.lock")==ERROR_SUCCESS,"private file lease");
      auto start=std::chrono::steady_clock::now();s=press(' ');auto elapsed=std::chrono::steady_clock::now()-start;
      held.Release();
      Check(!s.commit.empty()&&elapsed<std::chrono::milliseconds(300),"busy disk writer never blocks a commit");
      Check(engine.FlushLearning(),"queued selection persists after writer unlock");
      for(uint32_t schema=0;schema<ime::kSchemaCount;++schema){
        auto code=yanvy::Utf8(ime::kSchemaExamples[schema]);Check(data.Remember(schema,code,u8"你好",true),"manual mapping per input scheme");
        engine.SelectSchema(ime::kSchemaIds[schema]);s=type(code);Check(s.candidates.size()&&s.candidates[0]==u8"你好","personal candidates in each of five schemes");
        engine.Clear();
      }
    }
    auto encrypted=Read(data.File());{std::ofstream f(data.File(),std::ios::binary);f<<"corrupted-synthetic-snapshot";}
    Check(!data.Remember(1,"ceshi",u8"测试用语"),"corrupt data cannot be silently overwritten");
    Check(Read(data.File())=="corrupted-synthetic-snapshot","failed write preserves corrupt snapshot for user action");
    {
      // An unreadable store (restored backup, other account) falls back to
      // the fixed candidates in every scheme, including Wubi's fourth key.
      ime::Engine rime(shared.u8string(),profile.u8string());yanvy::PersonalizedEngine engine(rime,root);
      engine.SelectSchema("wubi86");ime::Snapshot s;
      for(char c:std::string("wqvb"))s=engine.Key(c,yanvy::kLearningAllowed).state;
      Check(s.handled&&!s.candidates.empty(),"corrupt store keeps Wubi fourth-key candidates");
      s=engine.Key('g',yanvy::kLearningAllowed).state;
      Check(s.handled&&!s.commit.empty()&&s.input=="g","corrupt store keeps Wubi auto-commit");
      engine.SelectSchema("pinyin_simp");s={};
      for(char c:std::string("nihao"))s=engine.Key(c,yanvy::kLearningAllowed).state;
      Check(!s.candidates.empty()&&s.candidates[0]==u8"你好","corrupt store shows fixed pinyin candidates");
    }
    auto orphan=data.Directory()/L"pending-{E9FDF78B-B2F2-45BE-8E86-5FD7C300EBB0}.dat";
    {std::ofstream f(orphan,std::ios::binary);f.write(encrypted.data(),std::streamsize(encrypted.size()));}
    {std::ofstream f(data.Directory()/L"notes.txt");f<<"synthetic unrelated file";}
    Enable(root,false);Check(data.Clear()&&!std::filesystem::exists(data.File())&&!std::filesystem::exists(orphan),"clear removes encrypted data and crash leftovers");
    Check(Read(data.Directory()/L"notes.txt")=="synthetic unrelated file","clear preserves unrelated files");
    Check(!data.Remember(1,"nihao",u8"您好")&&!std::filesystem::exists(data.File()),"paused writer cannot resurrect cleared data");
    const auto obsolete=yanvy::LearningRevision(root);WritePrivateProfileStringW(L"learning",L"change_id",L"synthetic-new-generation",(root/L"settings.ini").c_str());Enable(root,true);
    Check(!data.Remember(1,"nihao",u8"您好",false,&obsolete)&&!std::filesystem::exists(data.File()),"old queued selection stays deleted even after re-enabling");
    Check(reopened.Entries().empty(),"running reader notices clear");
    std::ofstream report(root/L"result.txt");report<<"PASS "<<checks<<" checks\n";std::cout<<"PASS "<<checks<<" checks\n";return 0;
  }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<"\n";return 1;}
}
