// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "local_learning.hpp"
#include "learning_recorder.hpp"
#include "ime_core.hpp"

namespace yanvy {
// Keeps fixed Rime policy intact. Personalized candidates are bounded data,
// mapped explicitly to Rime indices; virtual paging never drops raw candidates.
class PersonalizedEngine {
 public:
  PersonalizedEngine(ime::Engine& engine,std::filesystem::path user):engine_(engine),user_(std::move(user)),learning_(user_),recorder_(user_){raw_=engine_.State();}
  bool FlushLearning(){return recorder_.Flush();}
  void SelectSchema(const std::string& id){engine_.SelectSchema(id);raw_=engine_.State();page_=highlight_=0;ResetMenu();}
  ime::Snapshot Clear(){raw_=engine_.Clear();page_=highlight_=0;allowed_=false;ResetMenu();return raw_;}
  ime::Snapshot State(){auto state=Display();state.commit.clear();return state;}
  ime::Snapshot Key(int key,uint32_t modifiers){
    // Old clients have no scope attestation and therefore remain no-learning.
    const bool allowed=(modifiers&kLearningAllowed)!=0;modifiers&=~kLearningAllowed;
    // Never reinterpret a number/Space against a different list from the one
    // shown. A privacy change cancels a visible personal composition first.
    if(menu_valid_&&!visible_.empty()&&(!allowed||!LearningEnabled(user_))){
      Clear();if(key==' '||(key>='0'&&key<='9')||key==0xff54||key==0xff52||key==0xff55||key==0xff56){raw_.handled=true;return raw_;}
    }
    if(allowed_!=allowed){page_=highlight_=0;allowed_=allowed;ResetMenu();}
    auto before=raw_;auto menu=Menu();
    if(!menu.empty()&&modifiers==0){
      const int count=int(menu.size());
      if(key==0xff54||key==0xff52){highlight_=std::clamp(highlight_+(key==0xff54?1:-1),0,count-1);return Handled();}
      if(key==0xff56||key=='='||key==0xff55||key=='-'){
        if(key==0xff55||key=='-'){if(page_>0)--page_;}else if(has_next_&&page_<9999)++page_;
        highlight_=0;menu_valid_=false;return Handled();
      }
      int choice=key==' '?highlight_:(key>='1'&&key<='9'?key-'1':key=='0'?9:-1);
      if(choice>=0&&choice<count){
        const auto selected=menu[size_t(choice)];
        if(selected.personal){raw_=engine_.Clear();raw_.commit=selected.text;raw_.handled=true;}
        else raw_=engine_.SelectCandidate(selected.index);
        Learn(before,0);page_=highlight_=0;ResetMenu();return Finish();
      }
    }
    raw_=engine_.Key(key,int(modifiers));Learn(before,key);page_=highlight_=0;ResetMenu();return Finish();
  }
 private:
  struct Item{std::string text;size_t index=0;bool personal=false;};
  void ResetMenu(){menu_valid_=known_loaded_=false;visible_.clear();known_.clear();}
  uint32_t Schema()const{for(uint32_t i=0;i<ime::kSchemaCount;++i)if(raw_.schema==ime::kSchemaIds[i])return i;return ime::kSchemaCount;}
  void Learn(const ime::Snapshot& before,int key) noexcept {try{
    if(!allowed_||!LearningEnabled(user_)||raw_.commit.empty())return;
    // Storage failure never fails input. Corrupt data is left intact for the
    // user to clear explicitly; it is not replaced by an empty dictionary.
    std::string code=before.input;
    if(raw_.input.empty()&&((key>='a'&&key<='z')||key==';'))code.push_back(char(key));
    recorder_.Remember(Schema(),code,raw_.commit);
    }catch(...){/* Personalization failure must never discard an input commit. */}
  }
  std::vector<Item> Menu(){
    if(!allowed_||!LearningEnabled(user_)||raw_.input.empty()||!engine_.CaretAtEnd())return {};
    if(menu_valid_)return visible_;
    has_next_=false;
    try{
      if(!known_loaded_){known_=learning_.Suggest(Schema(),raw_.input);known_loaded_=true;}
      const auto& known=known_;if(known.empty()){menu_valid_=true;visible_.clear();return {};}
      const size_t start=size_t(page_)*10,needed=start+11;std::vector<Item> found;
      for(const auto& e:known)found.push_back({e.text,0,true});
      // Fetch lazily in small batches, preserving the complete Rime list.
      size_t cursor=0;bool ended=false;
      while(found.size()<needed&&!ended){
        auto batch=engine_.CandidateSlice(cursor,32);ended=batch.size()<32;
        for(const auto& e:batch){
          if(std::none_of(known.begin(),known.end(),[&](const auto& k){return k.text==e.text;}))found.push_back({e.text,e.index,false});
        }
        cursor+=batch.size();if(batch.empty())break;
      }
      has_next_=found.size()>start+10;
      if(start>=found.size()){page_=highlight_=0;return Menu();}
      auto end=std::min(found.size(),start+10);visible_={found.begin()+start,found.begin()+end};menu_valid_=true;return visible_;
    }catch(...){known_.clear();visible_.clear();menu_valid_=known_loaded_=true;return {};}
  }
  ime::Snapshot Display(){
    auto state=raw_;auto menu=Menu();if(menu.empty())return state;
    state.candidates.clear();for(const auto& item:menu)state.candidates.push_back(item.text);
    state.page=page_;state.highlighted=std::min(highlight_,int(menu.size())-1);state.last_page=!has_next_;return state;
  }
  ime::Snapshot Handled(){auto state=Display();state.handled=true;state.commit.clear();return state;}
  ime::Snapshot Finish(){auto state=Display();raw_.commit.clear();return state;}
  ime::Engine& engine_;std::filesystem::path user_;LocalLearning learning_;LearningRecorder recorder_;ime::Snapshot raw_;
  int page_=0,highlight_=0;bool has_next_=false,allowed_=false;
  std::vector<LearnedPhrase> known_;std::vector<Item> visible_;bool known_loaded_=false,menu_valid_=false;
};
}
