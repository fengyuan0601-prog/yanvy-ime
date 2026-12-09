// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "learning_recorder.hpp"
#include "ime_core.hpp"
#include <optional>
#include <utility>

namespace yanvy {
struct InputResult {
  ime::Snapshot state;
  bool confirm_learning = false;
  bool select_again = false;
};

// Personal candidates sit in front of Rime's list. Every displayed row retains
// its identity until the composition changes or the user requests another page.
class PersonalizedEngine {
 public:
  PersonalizedEngine(ime::Engine& engine, std::filesystem::path user)
      : engine_(engine), user_(std::move(user)), learning_(user_), recorder_(user_), raw_(engine_.State()) {}

  void SelectSchema(const std::string& id) {
    engine_.SelectSchema(id);
    raw_ = engine_.State();
    ResetMenu();
    pending_.reset();
  }

  ime::Snapshot Clear() {
    raw_ = engine_.Clear();
    ResetMenu();
    pending_.reset();
    return raw_;
  }

  ime::Snapshot State() const { return Display(); }

  ime::Snapshot ReplayCode(int key) {
    pending_.reset();
    raw_=engine_.Key(key,0,false);
    ResetMenu();
    return raw_;
  }

  InputResult Key(int key, uint32_t modifiers, uint16_t receipt=0) {
    return Process(key, modifiers, receipt, false);
  }

  InputResult Select(int index, uint32_t modifiers, uint16_t receipt=0) {
    return Process(index, modifiers, receipt, true);
  }

  bool Confirm(uint16_t receipt) noexcept {
    if (!pending_ || !receipt || receipt != pending_->receipt) return false;
    auto selection = std::exchange(pending_, std::nullopt);
    try {
      if (GetTickCount64() >= selection->expires || !LearningEnabled(user_) ||
          LearningRevision(user_) != selection->revision) return false;
      recorder_.Remember(selection->schema, selection->code, selection->text, selection->revision);
      return true;
    } catch (...) { return false; }
  }

  bool FlushLearning() { return recorder_.Flush(); }

 private:
  // Match the shipped built-in page so the window and shortcuts stay familiar.
  static constexpr size_t kPageSize = 5;
  struct Choice { std::string text; size_t index = 0; bool personal = false; };
  struct Pending {
    uint16_t receipt;
    ULONGLONG expires;
    uint32_t schema;
    std::string code, text;
    std::wstring revision;
  };

  uint32_t Schema() const {
    for (uint32_t i=0; i<ime::kSchemaCount; ++i)
      if (raw_.schema == ime::kSchemaIds[i]) return i;
    return ime::kSchemaCount;
  }

  bool HasOverlay() const { return !choices_.empty(); }
  size_t PageStart() const { return page_ * kPageSize; }
  size_t PageCount() const { return std::min(kPageSize, choices_.size() - PageStart()); }
  bool HasNextPage() const { return choices_.size() > PageStart() + kPageSize; }

  void ResetMenu() {
    choices_.clear();
    personal_count_ = rime_index_ = page_ = highlight_ = 0;
    rime_at_end_ = false;
  }

  void FillPage() {
    const size_t needed = PageStart() + kPageSize + 1;
    while (choices_.size() < needed && !rime_at_end_) {
      const auto batch = engine_.CandidateSlice(rime_index_, 16);
      rime_at_end_ = batch.size() < 16;
      for (const auto& candidate : batch) {
        auto personal_end = choices_.begin() + personal_count_;
        if (std::none_of(choices_.begin(), personal_end,
                         [&](const Choice& item){ return item.text == candidate.text; }))
          choices_.push_back({candidate.text, candidate.index, false});
      }
      rime_index_ += batch.size();
    }
  }

  void BuildMenu(const std::wstring& revision,bool automatic) noexcept {
    try {
      if (!LocalLearning::Code(raw_.input) || !engine_.CaretAtEnd()) return;
      const auto entries = learning_.Suggest(Schema(), raw_.input);
      for (const auto& entry : entries) if(automatic||entry.manual)choices_.push_back({entry.text, 0, true});
      personal_count_ = choices_.size();
      if (personal_count_) {
        menu_revision_ = revision;
        menu_automatic_=automatic;
        FillPage();
      }
    } catch (...) {
      ResetMenu();
    }
  }

  ime::Snapshot Display() const {
    auto state = raw_;
    state.commit.clear();
    if (HasOverlay()) {
      state.candidates.clear();
      for (size_t i=0; i<PageCount(); ++i) state.candidates.push_back(choices_[PageStart()+i].text);
      state.page = int(page_);
      state.highlighted = int(highlight_);
      state.last_page = !HasNextPage();
    }
    return state;
  }

  int RequestedRow(int key, uint32_t modifiers, bool select) const {
    if (select) return key;
    if (modifiers & ~2u) return -1;  // Caps Lock alone does not shift numbers.
    if (key == ' ') return int(highlight_);
    return key >= '1' && key <= '5' ? key - '1' : -1;
  }

  bool Navigate(int key, uint32_t modifiers) {
    if (modifiers & ~2u) return false;
    if (key == 0xff54 && highlight_+1 < PageCount()) ++highlight_;
    else if (key == 0xff52 && highlight_) --highlight_;
    else if (key == 0xff56 || key == '=' || key == '.' || key == 0xff54) {
      if (HasNextPage()) {
        ++page_;
        highlight_ = 0;
        FillPage();
      }
    } else if (key == 0xff55 || key == '-' || key == 0xff52 || (key == ',' && page_)) {
      if (page_) {
        --page_;
        highlight_ = key == 0xff52 ? PageCount()-1 : 0;
      }
    } else return false;
    return true;
  }

  void Stage(uint16_t receipt, const std::wstring& revision, std::string code, int key) noexcept {
    try {
      // A partial selection cannot teach a mapping for the complete code.
      // Characters used to continue typing, including Chinese punctuation,
      // must not become part of the saved phrase for a previous code.
      if (!receipt || !raw_.input.empty() || !LocalLearning::Text(raw_.commit, false)) return;
      if (key && key != ' ' && (key < '0' || key > '9')) return;
      if (!LocalLearning::Code(code)) return;
      pending_ = Pending{receipt, GetTickCount64()+2000, Schema(), std::move(code), raw_.commit, revision};
    } catch (...) {}
  }

  InputResult Process(int key, uint32_t modifiers, uint16_t receipt, bool select) {
    pending_.reset();
    const bool personal=(modifiers&(kLearningAllowed|kManualPhrasesAllowed))&&LearningEnabled(user_);
    const bool automatic=personal&&(modifiers&kLearningAllowed);
    const auto revision=personal?LearningRevision(user_):std::wstring{};
    modifiers &= ~(kLearningAllowed|kManualPhrasesAllowed);
    const std::string code = raw_.input;
    const std::string preedit = raw_.preedit;
    const int cursor = raw_.cursor;
    const bool was_at_end = engine_.CaretAtEnd();

    if (HasOverlay()) {
      const int row = RequestedRow(key, modifiers, select);
      const bool same_scope=personal&&automatic==menu_automatic_&&revision==menu_revision_;
      if (row >= 0) {
        if (size_t(row) >= PageCount()) {
          if (!same_scope) ResetMenu();
          return Handled();
        }
        const auto choice = choices_[PageStart()+size_t(row)];
        if (choice.personal && !same_scope) {
          ResetMenu();
          // Show the fixed list for the same code, without consuming the
          // composition or assigning a different word to the pressed key.
          return Handled(true);
        }
        if (choice.personal) {
          raw_ = engine_.Clear();
          raw_.handled = true;
          raw_.commit = choice.text;
        } else {
          raw_ = engine_.SelectCandidate(choice.index);
        }
        return Finish(code,preedit,cursor,was_at_end,personal,automatic&&same_scope,receipt,revision,0);
      }
      if (!same_scope) ResetMenu();
      else if (Navigate(key, modifiers)) return Handled();
    }

    // Rime commits its own highlighted candidate when another key ends the
    // composition (punctuation, Wubi's fifth key). Commit the row the user
    // actually sees highlighted instead.
    std::string shown, fixed;
    if (!select && HasOverlay()) {
      shown = choices_[PageStart()+highlight_].text;
      if (raw_.highlighted >= 0 && size_t(raw_.highlighted) < raw_.candidates.size())
        fixed = raw_.candidates[size_t(raw_.highlighted)];
    }

    if (select) {
      if (key < 0 || size_t(key) >= raw_.candidates.size()) return Handled();
      raw_ = engine_.SelectCandidateOnPage(size_t(key));
    } else {
      bool finalize_wubi=true;
      if(personal&&Schema()==0&&was_at_end&&code.size()==3&&
          modifiers==0&&key>='a'&&key<='z'){
        auto full_code=code+static_cast<char>(key);
        // An unreadable store (other account, restored backup, corruption)
        // must fall back to the fixed candidates, never fail the key.
        try{
          const auto entries=learning_.Suggest(0,full_code);
          finalize_wubi=std::none_of(entries.begin(),entries.end(),[&](const auto& entry){return automatic||entry.manual;});
        }catch(...){finalize_wubi=true;}
      }
      raw_ = engine_.Key(key, int(modifiers),finalize_wubi);
      if (!shown.empty() && !fixed.empty() && shown != fixed &&
          raw_.commit.compare(0, fixed.size(), fixed) == 0 &&
          raw_.input.compare(0, code.size(), code) != 0) {
        const auto tail = raw_.commit.substr(fixed.size());
        // Only a fully consumed composition is remapped; leftover code means
        // Rime confirmed a partial candidate instead.
        if (std::none_of(tail.begin(), tail.end(), [](char c){ return c >= 'a' && c <= 'z'; }))
          raw_.commit = shown + tail;
      }
    }
    return Finish(code,preedit,cursor,was_at_end,personal,automatic,receipt,revision,select?0:key);
  }

  InputResult Handled(bool select_again=false) const {
    auto state = Display();
    state.handled = true;
    return {std::move(state), false, select_again};
  }

  InputResult Finish(const std::string& code, const std::string& preedit, int cursor,
                     bool was_at_end,bool personal,bool automatic,uint16_t receipt, const std::wstring& revision, int key) {
    if (automatic && was_at_end) Stage(receipt, revision, code, key);
    if (raw_.input != code || raw_.preedit != preedit || raw_.cursor != cursor || !raw_.commit.empty()) {
      ResetMenu();
      if(personal)BuildMenu(revision,automatic);
    }
    auto state = Display();
    state.commit = std::exchange(raw_.commit, {});
    return {std::move(state), pending_.has_value(), false};
  }

  ime::Engine& engine_;
  std::filesystem::path user_;
  LocalLearning learning_;
  LearningRecorder recorder_;
  ime::Snapshot raw_;
  std::vector<Choice> choices_;
  std::wstring menu_revision_;
  size_t personal_count_ = 0, rime_index_ = 0, page_ = 0, highlight_ = 0;
  bool rime_at_end_ = false,menu_automatic_=false;
  std::optional<Pending> pending_;
};
}
