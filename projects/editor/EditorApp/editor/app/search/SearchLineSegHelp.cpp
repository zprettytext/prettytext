#include "stdafx.h"
#include "SearchLineSegHelp.h"

namespace editor_app 
{
  void SearchLineSegHelp::SegmentSearchResult(editor_model::TextLine* line, editor_model::AppSearchResult* res)
  {
    if (nullptr == res)
    {
      return;
    }
    _line_iter.attach(line);

    int startIndex = 0;
    while (startIndex < res->count)
    {
      startIndex = GetSegmentLine(res, startIndex);
    }
  }

  int SearchLineSegHelp::GetSegmentLine(editor_model::AppSearchResult* res, int startIndex)
  {
    int curIndex = startIndex;

    _line_iter.GotoChPos(res->GetEndOffset(curIndex));
    int cache_cur_str_pos = (int)_line_iter.StrPos();
    int cache_cur_char_pos = (int)_line_iter.ChPos();
    
    while (curIndex < res->count - 1 && res->GetEndOffset(curIndex + 1) - _cur_char_pos <= 200)
    {
      curIndex++;
      _line_iter.GotoChPos(res->GetEndOffset(curIndex));
      cache_cur_str_pos = (int)_line_iter.StrPos();
      cache_cur_char_pos = (int)_line_iter.ChPos();
    }

    if (_line_iter.ChPos() - _cur_char_pos > 200 || _cur_char_pos > 0)
    {
      bool hasSavePos = false;
      int boundary = 0;
      editor_model::LineIterator line_pre_iter(_line_iter);
      int minScanPos = std::max(_cur_char_pos, (int)_line_iter.ChPos() - 200);
      while (line_pre_iter.ChPos() > minScanPos)
      {
        line_pre_iter.prev();
        if (is_word_boundary(line_pre_iter._value) && line_pre_iter.ChPos() < res->GetStartOffset(startIndex))
        {
          line_pre_iter.save_pos();
          hasSavePos = true;
          boundary++;
          if (boundary >= 5)
          {
            break;
          }
        }
      }
      if (hasSavePos)
      {
        line_pre_iter.restore_pos();
        line_pre_iter.step_next();
      }
      _cur_str_pos  = (int)line_pre_iter.StrPos();
      _cur_char_pos = (int)line_pre_iter.ChPos();
    }
    
    int maxChpos = INT_MAX;
    if (curIndex < res->count - 1)
    {
      maxChpos = res->pos[curIndex + 1].GetLine();
    }

    bool hasSavePos = false;
    bool hasGoEnd = false;
    while (_line_iter.ChPos() < maxChpos && _line_iter.ChPos() - _cur_char_pos < 200)
    {
      if (_line_iter.IsEnter())
      {
        _line_iter.prev();
        hasGoEnd = true;
        break;
      }

      if (!_line_iter.step_next())
      {
        hasGoEnd = true;
        break;
      }
     
      if (is_word_boundary(_line_iter._value))
      {
        _line_iter.save_pos();
        hasSavePos = true;
      }
    }

    if (hasSavePos && !hasGoEnd)
    {
      _line_iter.restore_pos();
    }

    SearchResultSegout result;
    result.ch_offset  = _cur_char_pos;
    result.str_offset = _cur_str_pos;
    result.str_len    = (int)_line_iter.StrPos() - _cur_str_pos + 2; // line text + '\n'
    result.start_index = startIndex;
    result.count = curIndex - startIndex + 1;
    
    std::string prefix = "  " + std::to_string(res->lineNumber + 1);
    prefix += ":";
    prefix += std::to_string(_cur_char_pos);
    prefix += " ";

    int pos = 0;
    memcpy(result.buffer, prefix.c_str(), prefix.length());
    pos += prefix.length();
    memcpy(result.buffer + pos,_line_iter._start + _cur_str_pos,  1 + (int)_line_iter.StrPos() - _cur_str_pos);
    pos += 1 + (int)_line_iter.StrPos() - _cur_str_pos;
    memcpy(result.buffer + pos, "\n",1);
    pos += 1;

    result.displayPrefixLen = prefix.length();
    _cur_str_pos  =  cache_cur_str_pos;
    _cur_char_pos =  cache_cur_char_pos;

    _segmentResults.push_back(result);

    return curIndex + 1;
  } 
}