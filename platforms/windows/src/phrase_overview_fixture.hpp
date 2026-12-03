// SPDX-License-Identifier: BSD-3-Clause
// Exercises the real settings controls with a preview-owned synthetic snapshot.
UINT_PTR exercise_timer=0;
unsigned exercise_step=0,exercise_waits=0;
HANDLE exercise_lock=INVALID_HANDLE_VALUE;
void ExercisePhraseFlow(){
  if((!loaded_phrases||phrase_load.valid()||saving_phrase)&&++exercise_waits<16)return;
  exercise_waits=0;
  const auto finish=[&](bool passed){
    KillTimer(nullptr,exercise_timer);exercise_timer=0;
    if(exercise_lock!=INVALID_HANDLE_VALUE){CloseHandle(exercise_lock);exercise_lock=INVALID_HANDLE_VALUE;}
    std::ofstream report(preview_root/L"native-phrase-flow.txt");
    report<<(passed?"PASS":"FAIL")<<" step="<<exercise_step<<'\n';
    status=passed?L"合成词句验收通过":L"合成词句验收未通过";
    Sync();
  };
  const unsigned step=exercise_step++;
  std::ofstream(preview_root/L"native-phrase-flow-progress.txt",std::ios::app)<<step<<'\n';
  switch(step){
    case 0:
      if(phrases.size()!=5000||matches.size()!=5000){finish(false);break;}
      SetFocus(phrase_search);SetWindowTextW(phrase_search,L"会议纪要");
      break;
    case 1:
      if(matches.size()!=1){finish(false);break;}
      OpenDetail(0,true);
      if(!expanded||!IsWindowVisible(phrase_canvas)){finish(false);break;}
      break;
    case 2:
      SendMessageW(window,WM_COMMAND,PhraseAction,0);
      SetWindowTextW(edit_text,L"这次修改取消");
      break;
    case 3:
      SendMessageW(window,WM_COMMAND,PhraseCancel,0);
      if(editing||expanded||phrases[matches[0]].value.text!=Utf8(L"会议纪要已整理"))finish(false);
      break;
    case 4:
      OpenDetail(0,true);
      SendMessageW(window,WM_COMMAND,PhraseAction,0);
      SetWindowTextW(edit_text,L"您好");
      break;
    case 5:
      exercise_lock=CreateFileW(LocalLearning(preview_root).File().c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
      if(exercise_lock==INVALID_HANDLE_VALUE){finish(false);break;}
      SendMessageW(window,WM_COMMAND,PhraseAction,0);
      break;
    case 6:
      if(!editing||WindowText(edit_text)!=L"您好"||WindowText(edit_feedback).find(L"保存失败")==std::wstring::npos){finish(false);break;}
      CloseHandle(exercise_lock);exercise_lock=INVALID_HANDLE_VALUE;
      SendMessageW(window,WM_COMMAND,PhraseAction,0);
      break;
    case 7:
      if(editing||expanded||!matches.empty()||WindowText(phrase_search)!=L"会议纪要"||
          status.find(L"已不匹配")==std::wstring::npos){finish(false);break;}
      break;
    case 8:
      SetWindowTextW(phrase_search,L"nihao");
      break;
    case 9:
      if(matches.size()!=1||phrases[matches[0]].value.text!=Utf8(L"您好")){finish(false);break;}
      ReadPhrases();
      break;
    case 10:
      if(matches.size()!=1||phrases[matches[0]].value.text!=Utf8(L"您好")){finish(false);break;}
      SetWindowTextW(phrase_search,L"");
      SendMessageW(source_filter,CB_SETCURSEL,2,0);
      SendMessageW(window,WM_COMMAND,MAKEWPARAM(PhraseFilter,CBN_SELCHANGE),0);
      if(matches.size()!=1||phrases[matches[0]].value.manual)finish(false);
      break;
    case 11:
      SendMessageW(source_filter,CB_SETCURSEL,0,0);
      SendMessageW(phrase_sort,CB_SETCURSEL,2,0);
      SendMessageW(window,WM_COMMAND,MAKEWPARAM(PhraseSort,CBN_SELCHANGE),0);
      if(matches.size()!=5000){finish(false);break;}
      ListView_EnsureVisible(phrase_list,120,FALSE);
      {
        const int top=ListView_GetTopIndex(phrase_list);
        OpenDetail(top+1,true);
        auto first=expanded;
        OpenDetail(top+2+DetailRows,true);
        if(!first||!expanded||SamePhrase(*first,*expanded)){finish(false);break;}
        RevealDetail(false);
        if(reveal_at||!IsWindowVisible(phrase_canvas)){finish(false);break;}
        CloseDetail(true);
        if(ListView_GetTopIndex(phrase_list)!=top){finish(false);break;}
      }
      break;
    case 12:
      SetWindowTextW(phrase_search,L"nihao");
      break;
    case 13:
      finish(matches.size()==1&&phrases[matches[0]].value.text==Utf8(L"您好"));
      break;
  }
}
