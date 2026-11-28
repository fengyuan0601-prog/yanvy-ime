// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "local_learning.hpp"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace yanvy {
// Confirmed selections use a bounded in-memory queue instead of encrypting
// and flushing snapshots on the key thread. No plaintext spool is written.
class LearningRecorder {
 public:
  explicit LearningRecorder(std::filesystem::path root):root_(std::move(root)){}
  ~LearningRecorder(){ {std::lock_guard<std::mutex> lock(mutex_);stop_=true;}wake_.notify_all();if(worker_.joinable())worker_.join();}
  void Remember(uint32_t schema,const std::string& code,const std::string& text,const std::wstring& revision){
    if(!LocalLearning::Code(code)||!LocalLearning::Text(text,false))return;
    Pending value{schema,code,text,revision};
    {std::lock_guard<std::mutex> lock(mutex_);if(queue_.size()>=64)return;
      if(!worker_.joinable()){try{worker_=std::thread([this]{Run();});}catch(...){return;}}
      queue_.push_back(std::move(value));}wake_.notify_one();
  }
  bool Flush(){std::unique_lock<std::mutex> lock(mutex_);return idle_.wait_for(lock,std::chrono::seconds(5),[&]{return queue_.empty()&&!busy_;});}
 private:
  struct Pending{uint32_t schema;std::string code,text;std::wstring revision;};
  void Run() noexcept {try{
    LocalLearning data(root_);
    for(;;){Pending value;
      {std::unique_lock<std::mutex> lock(mutex_);wake_.wait(lock,[&]{return stop_||!queue_.empty();});if(queue_.empty()&&stop_)break;value=std::move(queue_.front());queue_.pop_front();busy_=true;}
      data.Remember(value.schema,value.code,value.text,false,&value.revision);
      std::fill(value.code.begin(),value.code.end(),0);std::fill(value.text.begin(),value.text.end(),0);
      {std::lock_guard<std::mutex> lock(mutex_);busy_=false;if(queue_.empty())idle_.notify_all();}
    }
    }catch(...){std::lock_guard<std::mutex> lock(mutex_);queue_.clear();busy_=false;idle_.notify_all();}
  }
  std::filesystem::path root_;std::mutex mutex_;std::condition_variable wake_,idle_;std::deque<Pending> queue_;
  bool stop_=false,busy_=false;std::thread worker_;
};
}
