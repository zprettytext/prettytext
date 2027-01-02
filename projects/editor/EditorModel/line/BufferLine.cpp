#pragma once
#include "stdafx.h"
#include "BufferLine.h"
#include "textbuffer/SharedLineText.h"

namespace editor_model
{

int BufferLine::GetSubLineCount()
{
  if (_head->_status & TEXTLINE_STATE_NORMAL_ITEM) {
     return 1;
  }
  return _head->_len;
}

void BufferLine::Init()
    {
      _len = _head->_status = 0;
      _data = 0;
      _shared = nullptr;
      _p_ex_items = NULL;
    }

    void BufferLine::SyncSharedLength()
    {
      if (_shared != nullptr) {
        _shared->SetLength(_len);
      }
    }

    bool BufferLine::EnsureUnique(TextLineTrait* pTait)
    {
      if (_shared == nullptr || !_shared->IsShared()) {
        return true;
      }

      SharedLineText* next =
          SharedLineText::Create(pTait->_pMemPool, _shared->HeadPad(), _shared->Data(), _len,
                                 _shared->Capacity());
      if (next == nullptr) {
        return false;
      }
      _shared->Release(pTait->_pMemPool);
      _shared = next;
      _data   = next->MutableRawBase();
      return true;
    }

    void BufferLine::FreeLineMem(TextLineTrait* pTait)
    {
      if (_shared != nullptr) {
        _shared->Release(pTait->_pMemPool);
        _shared = nullptr;
        return;
      }
      if (_head->_mem_mode == LINE_MEM_MODE_POOL) {
        SAFE_FREE_POOL(pTait->_pMemPool, _data);
      }
    }

    void BufferLine::DeInit(TextLineTrait* pTait)
    {
      FreeLineMem(pTait);
      p_ex_line_item* pTmp;
      while (_p_ex_items) {
        pTmp = _p_ex_items;
        _p_ex_items = _p_ex_items->p_next_item;
        pTait->_pMemPool->free_buffer(pTmp);
      }
    }

    int BufferLine::get_max_buf_len(TextLineTrait* pTait)
    {
      if (_shared != nullptr) {
        return _shared->HeadPad() + _shared->Capacity();
      }
      int ret = _len + pTait->_len_head_pad;
      if (_head->_mem_mode == LINE_MEM_MODE_POOL) {
        ret = _getValidBufferLen(_data);
      }
      return ret;
    }

    void BufferLine::Reset(TextLineTrait* pTait)
    {
      DeInit(pTait);
      Init();
    }

    void BufferLine::AddExLineItem(p_ex_line_item* p, int nType)
    {
      if (!p)
        return;
      p->item_type = nType;
      if (!_p_ex_items) {
        _p_ex_items = p;
        p->p_next_item = NULL;
      }
      else {
        p->p_next_item = _p_ex_items->p_next_item;
        _p_ex_items->p_next_item = p;
      }
    }

    p_ex_line_item* BufferLine::CheckGetExLineItem(TextLineTrait* pTait, int nType, int extraBytes)
    {
      p_ex_line_item* pRet = FindExLineItem(nType);
      if (!pRet) {
        int len = 0;
        switch (nType) {
        case TEXT_LINE_EX_HTTPLINK:
          len = 1024;
          pRet = (p_ex_line_item*)pTait->_pMemPool->malloc_buffer(len);
          break;
        case TEXT_LINE_EX_COLLAPSE:
          if (extraBytes < 0) extraBytes = 0;
          len = sizeof(p_line_collapse_item) + extraBytes + sizeof(p_ex_line_item) - 4;
          pRet = (p_ex_line_item*)pTait->_pMemPool->malloc_buffer(len);
          break;
        case TEXT_LINE_EX_CACHEDOCPOS:
          len = sizeof(p_cache_docpos_info) + sizeof(p_ex_line_item) - 4;
          pRet = (p_ex_line_item*)pTait->_pMemPool->malloc_buffer(len);
          new (pRet->data) p_cache_docpos_info;
          break;
        case TEXT_LINE_EX_CACHECHARPOS:
          len = sizeof(p_cache_charpos_info) + sizeof(p_ex_line_item) - 4;
          pRet = (p_ex_line_item*)pTait->_pMemPool->malloc_buffer(len);
          new (pRet->data) p_cache_charpos_info;
          break;
        default: break;
        }
        ZWASSERT(len > 0);
        AddExLineItem(pRet, nType);
      }

      return pRet;
    }

    p_ex_line_item* BufferLine::FindExLineItem(int nType)
    {
      p_ex_line_item* pRet = NULL;
      p_ex_line_item* pTmp = _p_ex_items;
      while (pTmp) {
        if (pTmp->item_type == nType) {
          pRet = pTmp;
          break;
        }
        pTmp = pTmp->p_next_item;
      }
      return pRet;
    }

    void* BufferLine::FindExLineItemGen(int nType)
    {
      p_ex_line_item* pItem = FindExLineItem(nType);
      if (pItem) {
        return pItem->data;
      }
      return NULL;
    }

    int BufferLine::GetLogicCharCount(TextLineTrait* pTait)
    {
      int nRet = _len;
      if (_head->_status & TEXTLINE_STATE_HAS_TAB) {
        int nTabCount = 0;
        unsigned char* data_start = Buffer(pTait);
        for (int i = 0; i < _len; i++) {
          if (data_start[i] == '\x09')
            nTabCount++;
        }
        nRet += nTabCount * (pTait->_tab_len - 1);
      }
      return nRet;
    }

    bool BufferLine::CheckTabChar(TextLineTrait* pTait)
    {
      bool bRet = false;

      unsigned char* data_start = Buffer(pTait);
      for (int i = 0; i < _len; i++) {
        if (data_start[i] == '\x09') {
          bRet = true;
        }
      }

      return bRet;
    }
    bool BufferLine::IsValidLine(TextLineTrait* pTait)
    {
      unsigned char* data_start = Buffer(pTait);
      for (int i = 0; i < _len; i++) {
        if (fast_isenter_char(data_start[i]))
        {
          if (i < _len - 2)
          {
            return false;
          }
        }
      }

      return true;
    }
    bool BufferLine::Insert(TextLineTrait* pTait, const unsigned char* pBuffer, int pos, int len)
    {
      if (!EnsureUnique(pTait)) {
        return false;
      }
      unsigned char* data_start = Buffer(pTait);

      memmove(data_start + pos + len, data_start + pos, sizeof(unsigned char) * (_len - pos));
      memcpy(data_start + pos, pBuffer, sizeof(unsigned char) * len);

      _len += len;
      SyncSharedLength();
      ZWASSERT(IsValidLine(pTait));
      return true;
    }

    bool BufferLine::Delete(TextLineTrait* pTait, int pos, int len)
    {
      if (pos < 0 || len <= 0 || pos >= _len)
        return false;
      if (!EnsureUnique(pTait)) {
        return false;
      }

      bool bRet = false;
      unsigned char* data_start = Buffer(pTait);

      if (len > _len - pos)
        len = _len - pos;
      memmove(data_start + pos, data_start + pos + len, sizeof(unsigned char) * (_len - pos - len));

      _len -= len;
      SyncSharedLength();
      bRet = true;

      return bRet;
    }

    bool BufferLine::BufferAppend(TextLineTrait* pTait, unsigned char* pBuffer, int len)
    {
      bool bRet = false;
      if (ReserveLength(pTait, _len + len)) {
        unsigned char* data_start = Buffer(pTait);

        memcpy(data_start + _len, pBuffer, sizeof(unsigned char) * len);
        _len += len;
        SyncSharedLength();
        bRet = true;
      }
      return bRet;
    }

   

    void __cdecl BufferLine::Format(TextLineTrait* pTait, unsigned char* pszFormat, ...)
    {
      _len = 0;

      va_list argList;
      va_start(argList, pszFormat);
      int len = vsnprintf(0, 0, (char*)pszFormat, argList);
      va_end(argList);
      va_start(argList, pszFormat);
      ReserveLength(pTait, len);
      unsigned char* data_start = Buffer(pTait);
      _len = vsnprintf((char*)data_start, len * sizeof(unsigned char), (char*)pszFormat, argList);
      SyncSharedLength();
      va_end(argList);
    }


    bool BufferLine::ReserveLength(TextLineTrait* pTait, int len, bool copyOld)
    {
      // Shared text: make it unique first, then grow by replacing the object.
      if (_shared != nullptr) {
        if (!EnsureUnique(pTait)) {
          return false;
        }
        if (_shared->Capacity() < len) {
          const int capacity = _shared->Capacity() > len ? _shared->Capacity() : len;
          SharedLineText* next = SharedLineText::Create(
              pTait->_pMemPool, _shared->HeadPad(), _shared->Data(), _len, capacity);
          if (next == nullptr) {
            return false;
          }
          _shared->Release(pTait->_pMemPool);
          _shared = next;
          _data   = next->MutableRawBase();
        }
        _head->_mem_mode = LINE_MEM_MODE_SHARED;
        return true;
      }

      bool bRet = true;
      int max_len = get_max_buf_len(pTait);
      int new_max_len = pTait->_len_head_pad + len;

      if (max_len < new_max_len) {
        int mem_mode = LINE_MEM_MODE_POOL;
        unsigned char* pTmp =
          (unsigned char*)pTait->_pMemPool->malloc_buffer(new_max_len * sizeof(unsigned char), true);

        // printf("ReserveLength:malloc len :%d\n",new_max_len);

        if (pTmp) {
          if (copyOld && _data && _len + pTait->_len_head_pad > 0) {
            memcpy(pTmp, _data, pTait->_len_head_pad + _len * sizeof(unsigned char));
          }
          FreeLineMem(pTait);
          _head->_mem_mode = mem_mode;
          _data = pTmp;
        }
        else {
          bRet = false;
        }
      }

      return bRet;
    }

    unsigned char *BufferLine::GoToPos(TextLineTrait *pTait, int pos, int *real_pos)
    {
      unsigned char *pRet = NULL;

      unsigned char *data_start = Buffer(pTait);
      int len                   = 0;
      if (pos >= _len) {
        if (real_pos)
          *real_pos = _len;
        pRet = NULL;
      } else {
        for (int i = 0; i < pos && len < _len; i++) {
          len += utf8_codesize((unsigned char)data_start[len]);
        }
        if (len < _len) {
          pRet = &data_start[len];
          if (real_pos)
            *real_pos = len;
        } else if ((len == _len)) {
          if (real_pos)
            *real_pos = len;
        }
      }

      return pRet;
    }
    wchar_t BufferLine::GetChar(TextLineTrait *pTait, int pos)
    {
      wchar_t ret         = 0;
      unsigned char *pRet = GoToPos(pTait, pos);

      if (pRet != NULL) {
        int n = 0;
        UTF8_TO_UNICODE(pRet, ret, n);
      }

      return ret;
    }

    bool BufferLine::IsWrappered()
    {
      return (FindExLineItem(TEXT_LINE_EX_WRAPPERINFO) != NULL);
    }

    bool BufferLine::IsCollapsed()
    {
      if (_head->_status & TEXTLINE_STATE_COLLAPSE) {
        return true;
      }
      return (FindExLineItem(TEXT_LINE_EX_COLLAPSE) != NULL);
    }

    p_line_collapse_item *BufferLine::CheckGetCollapseItem(TextLineTrait *pTait, int tailBytes)
    {
      p_ex_line_item *pItem = CheckGetExLineItem(pTait, TEXT_LINE_EX_COLLAPSE, tailBytes);
      if (pItem) {
        return (p_line_collapse_item *)pItem->data;
      }

      return nullptr;
    }

    p_cache_docpos_info* BufferLine::CheckGetDocCachePosItem(TextLineTrait* pTait)
    {
      p_ex_line_item* pItem = CheckGetExLineItem(pTait, TEXT_LINE_EX_CACHEDOCPOS);
      if (pItem) {
        return (p_cache_docpos_info*)pItem->data;
      }

      return nullptr;
    }

    p_cache_charpos_info* BufferLine::CheckGetCharCachePosItem(TextLineTrait* pTait)
    {
      p_ex_line_item* pItem = CheckGetExLineItem(pTait, TEXT_LINE_EX_CACHECHARPOS);
      if (pItem) {
        return (p_cache_charpos_info*)pItem->data;
      }
      return nullptr;
    }

    p_line_gc_info* BufferLine::CheckGetGcAttri(TextLineTrait* pTait, int count)
    {
      p_ex_line_item* pItem = FindExLineItem(TEXT_LINE_EX_GCATTRI);
      if (!pItem) {
        int len = sizeof(p_line_gc_info) + (count-1) * sizeof(uint32_t) + sizeof(p_ex_line_item);
        pItem = (p_ex_line_item*)pTait->_pMemPool->malloc_buffer(len);
        auto* gcData = new (pItem->data) p_line_gc_info;
        gcData->count = count;
        AddExLineItem(pItem, TEXT_LINE_EX_GCATTRI);
      }
      return (p_line_gc_info*)pItem->data;
    }

    p_line_collapse_item *BufferLine::GetCollapseInfo()
    {
      p_ex_line_item *pItem = FindExLineItem(TEXT_LINE_EX_COLLAPSE);
      if (pItem) {
        return (p_line_collapse_item *)pItem->data;
      }

      return nullptr;
    }

    p_line_wrap_info *BufferLine::GetWrapperInfo()
    {
      p_ex_line_item *pItem = FindExLineItem(TEXT_LINE_EX_WRAPPERINFO);
      if (pItem) {
        return (p_line_wrap_info *)pItem->data;
      }

      return NULL;
    }



    bool BufferLine::DeleteCommonExLineItem(TextLineTrait *pTait, int nType)
    {
      return DeleteCommonExLineItem(pTait, FindExLineItem(nType));
    }
    bool BufferLine::DeleteCommonExLineItem(TextLineTrait *pTait, p_ex_line_item *pItem)
    {
      if (pItem) {
        if (_p_ex_items == pItem) {
          _p_ex_items = _p_ex_items->p_next_item;
        } else {
          p_ex_line_item *pTmp = _p_ex_items;
          while (pTmp->p_next_item != pItem) {
            pTmp = pTmp->p_next_item;
          }
          pTmp->p_next_item = pItem->p_next_item;
        }
        pTait->_pMemPool->free_buffer(pItem);
        return true;
      }

      return false;
    }

    void BufferLine::DeleteExLineItem(TextLineTrait *pTait, int nType)
    {
      p_ex_line_item *pItem = FindExLineItem(nType);
      DeleteCommonExLineItem(pTait, pItem);
      return;
    }

    int BufferLine::get_wrapper_logic_line_by_chpos(int ch_pos)
    {
      int ret = 0;
      if (!IsWrappered())
        return ret;

      p_line_wrap_info *pWrapperInfo = GetWrapperInfo();
      if (ch_pos < _len - ch_pos) {
        ret = 0;
        while (ret < GetSubLineCount() && pWrapperInfo->wrap_item[ret].start_char_pos <= ch_pos) {
          ret++;
        }

        ret--;
      } else {
        ret = GetSubLineCount() - 1;
        while (ret > 0 && pWrapperInfo->wrap_item[ret].start_char_pos > ch_pos) {
          ret--;
        }
      }
      return ret;
    }

    int BufferLine::GetCharNumber(TextLineTrait *pTait)
    {
      int len                   = 0;
      int ret                   = 0;
      unsigned char *data_start = Buffer(pTait);
      for (int i = 0; len < _len; i++) {
        len += utf8_codesize((unsigned char)data_start[len]);
        ret++;
      }

      return ret;
    }

    int BufferLine::GetEnterLen(TextLineTrait *pTait)
    {
      int ret = 0;

      unsigned char *buffer = Buffer(pTait);
      if (_len > 0)
      {
        unsigned char* p = buffer + _len - 1;
        while (fast_isenter(*p))
        {
          ret++;
          p--;
          if (p <= buffer)
          {
            break;
          }
        }
      }


      return ret;
    }

    unsigned BufferLine::GetCharacterLengthExcludeEnter(TextLineTrait *pTait)
    {
      return GetCharNumber(pTait) - GetEnterLen(pTait);
    }

    bool BufferLine::IsNullLine(TextLineTrait *pTait)
    {
      return _len == EnterLen(pTait);
    }


     bool BufferLine::DeleteChar(TextLineTrait *pTait, int pos, int char_count)
    {
      if (pos < 0 || char_count <= 0 || pos >= _len)
        return false;
      if (!EnsureUnique(pTait))
        return false;

      bool bRet                 = false;
      unsigned char *data_start = GoToPos(pTait, pos);
      if (data_start) {
        intptr_t start_pos = data_start - Buffer(pTait);

        intptr_t len           = 0;
        intptr_t tmp           = 0;
        unsigned char *tmp_pos = data_start;
        for (intptr_t i = 0; i < char_count && start_pos + len < _len; i++) {
          tmp = utf8_codesize(*tmp_pos);
          len += tmp;
          tmp_pos += tmp;
        }

        memmove(data_start, tmp_pos, sizeof(unsigned char) * (_len - start_pos - len));

        _len -= (int)len;
        SyncSharedLength();
        bRet = true;
      }

      return bRet;
    }


     int BufferLine::EnterLen(TextLineTrait *pTait)
    {
      int ret = 0;

      if (_len > 0) {
        unsigned char *p = Buffer(pTait);
        if (fast_isenter(*(p + _len - 1))) {
          ret++;
          if (_len > 1 && fast_isenter(*(p + _len - 2))) {
            ret++;
          }
        }
      }
      return ret;
    }

    bool BufferLine::IsEndWithEnter(TextLineTrait *pTait)
    {
      bool bRet = false;

      if (_len > 0) {
        bRet = fast_isenter(*(Buffer(pTait) + _len - 1));
      }
      return bRet;
    }

}