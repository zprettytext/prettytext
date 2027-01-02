#include "stdafx.h"
#include "TextLine.h"
#include "textbuffer/SharedLineText.h"

namespace editor_model
{

namespace {
// Valid zero-filled placeholder returned for an empty pool line (its length is 0,
// so the bytes are never read beyond the head pad). Replaces the old per-file
// static empty line, so an empty line has no owned buffer and can be freed safely.
unsigned char gEmptyLineBuffer[128] = {0};
}  // namespace


    void TextLine::DeleteWrapperInfo()
    {
        TextLineTrait* pTait = GetTextLineTait();
        auto& lineInfo = LineInfo();
        if (!lineInfo.IsBufLine()) {
            return;
        }

        int subLines = lineInfo.GetSubLines();
        if (subLines > 1) {
            if (lineInfo.IsVisiable()) {
                EditorRBTreeDelta delta;
                delta._logicLines = 1 - subLines;
                _textTree->UpdateLineMetadata(_currentNode, delta);
            }
            lineInfo._p_buffer_line->DeleteCommonExLineItem(pTait, TEXT_LINE_EX_WRAPPERINFO);
            lineInfo.SetSubLines(1);
        }
    }

    void TextLine::DeleteLongLinePosCache()
    {
        if (GetLength() < CACHE_POSTION_LINE_LENGTH)
        {
            return;
        }

        TextLineTrait* pTait = GetTextLineTait();
        auto& lineInfo = LineInfo();
        if (!lineInfo.IsBufLine()) {
            return;
        }

        lineInfo._p_buffer_line->DeleteCommonExLineItem(pTait, TEXT_LINE_EX_CACHEDOCPOS);
        lineInfo._p_buffer_line->DeleteCommonExLineItem(pTait, TEXT_LINE_EX_CACHECHARPOS);
    }

    bool TextLine::InsertLinesAfterNoSkipBlock(int count)
    {
        ZWASSERT(IsValid());
        if (_currentNode->customData.InsertLines(_offset, count))
        {
            EditorRBTreeDelta delta(count, count);
            _textTree->UpdateLineMetadata(_currentNode, delta);
            return true;
        }
        return false;
    }

    int TextLine::GetCharCount()
    {
        BufferLine bufferLine;
        GetBufferLine(bufferLine);
        return bufferLine.GetCharNumber();
    }

    void TextLine::SetLength(int len)
    {
        ZWASSERT(len >= 0);
        auto& lineInfo = LineInfo();
        int oldLen = GetLength();

        // A shared line must be cloned before its length changes, otherwise the
        // snapshot's SharedLineText would be mutated. ReserveSpace clones when the
        // text is shared (and grows when needed).
        if (lineInfo.IsBufLine()) {
            BufferLine* p = lineInfo._p_buffer_line;
            if (p->_shared != nullptr && p->_shared->IsShared()) {
                ReserveSpace(len, true);
            }
        }
        else if (lineInfo._mem_mode == LINE_MEM_MODE_SHARED && lineInfo._line_data != nullptr &&
                 reinterpret_cast<SharedLineText*>(lineInfo._line_data)->IsShared()) {
            ReserveSpace(len, true);
        }

        lineInfo.SetLength(len);
        int byteDelta = len - oldLen;
        if (byteDelta != 0) {
            EditorRBTreeDelta delta;
            delta._byteOffset = byteDelta;
            _textTree->UpdateLineMetadata(_currentNode, delta);
        }
    }

    p_line_wrap_info* TextLine::GetHttpItem()
    {
        if (!IsBufLine())
        {
            return nullptr;
        }

        auto p = LineInfo()._p_buffer_line;

        p_ex_line_item* pItem = p->FindExLineItem(TEXT_LINE_EX_HTTPLINK);
        if (pItem) {
            return (p_line_wrap_info*)pItem->data;
        }

        return nullptr;
    }

    p_line_gc_info* TextLine::GetGcAttri()
    {
        if (!IsBufLine())
            return nullptr;

        auto p = LineInfo()._p_buffer_line;
        auto* pItem = p->FindExLineItem(TEXT_LINE_EX_GCATTRI);
        return pItem ? (p_line_gc_info*)pItem->data : nullptr;
    }

    p_line_gc_info* TextLine::CheckGetGcAttri(int count)
    {
        BufferLine* p = ConvertToBufferLine();
        if (!p)
            return nullptr;
        return p->CheckGetGcAttri(GetLineTrait(), count);
    }

    p_line_collapse_item* TextLine::CheckGetCollapseItem(int tailBytes)
    {
        BufferLine* p = ConvertToBufferLine();
        ZWASSERT(p);
        return p->CheckGetCollapseItem(GetLineTrait(), tailBytes);
    }

    p_cache_docpos_info* TextLine::CheckGetDocCachePosItem()
    {
        BufferLine* p = ConvertToBufferLine();
        ZWASSERT(p);
        return p->CheckGetDocCachePosItem(GetLineTrait());
    }

    p_cache_charpos_info* TextLine::CheckGetCharCachePosItem()
    {
        BufferLine* p = ConvertToBufferLine();
        ZWASSERT(p);
        return p->CheckGetCharCachePosItem(GetLineTrait());
    }

    bool TextLine::AppendText(const unsigned char* text, int len)
    {
        ZWASSERT(len >= 0);
        return Insert(text, GetLength(), len);
    }

    bool TextLine::ReserveSpace(int len, bool copyOld)
    {
        int bRet = FALSE;

        TextLineTrait* pTait = GetTextLineTait();
        int bufferLen = pTait->_len_head_pad + len;
        auto& lineInfo = LineInfo();

        /*if (lineInfo._mem_mode == LINE_MEM_MODE_FILEBUF) {
            if (lineInfo._len >= bufferLen) {
                return TRUE;
            }
        }*/

        if (lineInfo.IsBufLine()) {
            bRet = lineInfo._p_buffer_line->ReserveLength(pTait, len, copyOld);
        }
        else if (lineInfo._mem_mode == LINE_MEM_MODE_SHARED) {
            // Shared text: clone when another version references it, and grow by
            // replacing the object.
            SharedLineText* s = reinterpret_cast<SharedLineText*>(lineInfo._line_data);
            if (s->IsShared() || s->Capacity() < len) {
                const int capacity = s->Capacity() > len ? s->Capacity() : len;
                SharedLineText* next = SharedLineText::Create(pTait->_pMemPool, s->HeadPad(),
                                                              s->Data(), lineInfo._len, capacity);
                if (next != nullptr) {
                    s->Release(pTait->_pMemPool);
                    lineInfo._line_data = reinterpret_cast<unsigned char*>(next);
                    bRet = TRUE;
                }
            }
            else {
                bRet = TRUE;
            }
        }
        else {
            unsigned char* rawBuffer = RawBuffer();
            if (lineInfo._mem_mode == LINE_MEM_MODE_POOL) {
                if (lineInfo._line_data != nullptr &&
                    _getValidBufferLen(lineInfo._line_data) > bufferLen) {
                    return TRUE;
                }
            }
            unsigned char* pTmp = NULL;
            if (bufferLen <= MAX_BLOCK_LINE_LEN) {
                pTmp = (unsigned char*)pTait->_pMemPool->malloc_buffer(bufferLen, TRUE);
                if (pTmp) {
                    if (copyOld && rawBuffer) {
                        int copyLen = pTait->_len_head_pad + lineInfo._len;
                        if (copyLen > bufferLen) {
                            copyLen = bufferLen;
                        }
                        memcpy(pTmp, rawBuffer, copyLen);
                    }

                    // FreeLineMemory(pTait, lineInfo);
                    lineInfo._line_data = pTmp;
                    lineInfo._mem_mode = LINE_MEM_MODE_POOL;
                    return TRUE;
                }
            }

            void* pBuffer = pTait->_pMemPool->malloc_buffer(sizeof(BufferLine));
            BufferLine* p = new (pBuffer) BufferLine(&lineInfo);
            p->Init();
            lineInfo._status &= ~TEXTLINE_STATE_NORMAL_ITEM;

            if (p->ReserveLength(pTait, len + 16, FALSE)) {
                if (copyOld && rawBuffer) {
                    int copyLen = pTait->_len_head_pad + lineInfo._len;
                    if (copyLen > bufferLen) {
                        copyLen = bufferLen;
                    }
                    memcpy(p->_data, rawBuffer, pTait->_len_head_pad + lineInfo._len);
                }
                p->_len = lineInfo._len;
                lineInfo._len = 1;
                lineInfo._p_buffer_line = p;
                return TRUE;
            }
        }

        return FALSE;
    }

    TextLineTrait* TextLine::GetLineTrait()
    {
        return _textTree->GetLineTrait();
    }

    int TextLine::GetLengthExcludeEnter()
    {
        int len = GetLength();
        if (len == 0)
        {
            return 0;
        }
        int ret = len;
        auto p = Buffer();
        if (p[ret - 1] == '\x0a' || p[ret - 1] == '\x0d') {
            ret--;
            if (ret > 0 && (p[ret - 1] == '\x0a' || p[ret - 1] == '\x0d')) {
                ret--;
            }
        }

        return ret;
    }

    //
    //
    void TextLine::FreeLineMemory()
    {
        TextLineTrait* pTait = GetTextLineTait();
        auto& lineInfo = LineInfo();
        if (!lineInfo.IsBufLine()) {
            if (lineInfo._mem_mode == LINE_MEM_MODE_SHARED && lineInfo._line_data != nullptr) {
                reinterpret_cast<SharedLineText*>(lineInfo._line_data)->Release(pTait->_pMemPool);
            }
            else if (lineInfo._mem_mode == LINE_MEM_MODE_POOL) {
                SAFE_FREE_POOL(pTait->_pMemPool, lineInfo._line_data);
            }
        }
        else {
            BufferLine* p = lineInfo._p_buffer_line;
            if (p->_shared != nullptr) {
                p->_shared->Release(pTait->_pMemPool);
                p->_shared = nullptr;
            }
            else if (lineInfo._mem_mode == LINE_MEM_MODE_POOL) {
                SAFE_FREE_POOL(pTait->_pMemPool, p->_data);
            }
            SAFE_FREE_POOL(pTait->_pMemPool, lineInfo._line_data);
        }
    }

    int TextLine::GetLogicLines()
    {
        return LineInfo().GetLogicLines();
    }

    int TextLine::GetSubLines()
    {
        return LineInfo().GetSubLines();
    }

    int TextLine::GetLineNumber()
    {
        return _line;
    }

    int TextLine::GetLogicLine()
    {
        return _logicLine;
    }

    bool TextLine::IsCaretPosValid(TextLineTrait *pTait, int pos)
    {
      BufferLine bufferLine;
      GetBufferLine(bufferLine);
      ZWASSERT(bufferLine.IsValidLine(pTait));

      editor_model::LineIterator iter(this);
      int index = pos;
      while (iter.ChPos() > pos && index >= 0) {
        ZWASSERT(!fast_isenter(iter._value));
        iter.step_next();
        index--;
      }

      return true;
    }

    int TextLine::GetCharNumber()
    {
        BufferLine bufferLine;
        GetBufferLine(bufferLine);
        return bufferLine.GetCharNumber();
    }

    p_line_collapse_item* TextLine::GetCollapseInfo()
    {
        BufferLine bufferLine;
        GetBufferLine(bufferLine);
        return bufferLine.GetCollapseInfo();
    }

    bool TextLine::DeleteCommonExLineItem(int nType)
    {
        auto p = GetBufferLineRef();
        if (p)
        {
            return p->DeleteCommonExLineItem(_textTree->GetLineTrait(), nType);
        }
        return false;
    }

    void TextLine::GetLastLine()
    {
        if (_textTree)
        {
            _textTree->GetLastLine(*this);
        }
    }

    void TextLine::GetFirstLine()
    {
        if (_textTree)
        {
            _textTree->GetFirstLine(*this);
        }
    }

    bool TextLine::Insert(const unsigned char* pBuffer, int pos, int len)
    {

        if (len > 0)
        {
            ZWASSERT(pBuffer);
        }

        if (pBuffer == nullptr || len == 0)
        {
            return true;
        }

        DeleteLongLinePosCache();

        auto& lineInfo = LineInfo();
        TextLineTrait* pTait = GetTextLineTait();
        ReserveSpace(GetLength() + len, true);

        BufferLine bufferLine;
        GetBufferLine(bufferLine);
        bool bRet = bufferLine.Insert(pTait, pBuffer, pos, len);
        if (bRet) {
            SetLength(bufferLine._len);
        }

        return bRet;
    }

    bool TextLine::SetText(const unsigned char* pBuffer, int len)
    {
        DeleteWrapperInfo();
        SetLength(0);
        return Insert(pBuffer, 0, len);
    }

    int TextLine::GetLength()
    {
        auto& lineInfo = LineInfo();
        if (!IsBufLine()) {
            return lineInfo._len;
        }
        else {
            return ((BufferLine*)lineInfo._p_buffer_line)->_len;
        }
    }

    TextLineTrait* TextLine::GetTextLineTait()
    {
        return _textTree->GetLineTrait();
    }

    bool TextLine::NextVisableLine()
    {
        while (NextLine())
        {
            if (IsVisiable())
            {
                return true;
            }
        }
        return false;
    }

    bool TextLine::PreVisableLine()
    {
        while (PreLine()) {
            if (IsVisiable()) {
                return true;
            }
        }
        return false;
    }

    bool TextLine::NextLine()
    {
        ZWASSERT(IsValid());

        if (_offset < _currentNode->selfDelta._lines - 1) {
            _logicLine += GetLogicLines();
            _line++;
            _offset++;
            return true;
        }
        else {
            auto node = _currentNode->next();
            if (nullptr != node && node != EditorRBTreeNode::SENTINEL) {
                _logicLine += GetLogicLines();
                _line++;
                _currentNode = node;
                _offset = 0;
                return true;
            }
        }
        return false;
    }

    bool TextLine::PreLine()
    {
        ZWASSERT(IsValid());

        if (_offset > 0) {
            _line--;
            _offset--;
            _logicLine -= GetLogicLines();
            return true;
        }
        else {
            auto node = _currentNode->prev();
            if (nullptr != node && node != EditorRBTreeNode::SENTINEL) {
                _line--;
                _currentNode = node;
                _offset = _currentNode->selfDelta._lines - 1;
                _logicLine -= GetLogicLines();
                return true;
            }
        }
        return false;
    }

    int TextLine::GetEnterLen()
    {
        int ret = 0;

        unsigned char* buffer = Buffer();
        int len = GetLength();
        if (len > 0)
        {
            unsigned char* p = buffer + len - 1;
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

    unsigned char* TextLine::Buffer()
    {
        TextLineTrait* pTait = GetTextLineTait();
        auto& lineInfo = LineInfo();
        if (!IsBufLine()) {
            if (lineInfo._mem_mode == LINE_MEM_MODE_FILEBUF) {
                return pTait->_originFileBuf + lineInfo._offset;
            }
            if (lineInfo._mem_mode == LINE_MEM_MODE_SHARED) {
                return reinterpret_cast<SharedLineText*>(lineInfo._line_data)->MutableData();
            }
            if (lineInfo._line_data == nullptr) {
                return gEmptyLineBuffer + pTait->_len_head_pad;
            }
            return lineInfo._line_data + pTait->_len_head_pad;
        }
        else {
            BufferLine* p = lineInfo._p_buffer_line;
            if (p->_shared != nullptr) {
                return p->_shared->MutableData();
            }
            return p->_data + pTait->_len_head_pad;
        }

        return nullptr;
    }

    unsigned char* TextLine::RawBuffer()
    {
        TextLineTrait* pTait = GetTextLineTait();
        auto& lineInfo = LineInfo();
        if (!lineInfo.IsBufLine()) {
            if (lineInfo._mem_mode == LINE_MEM_MODE_FILEBUF) {
                return pTait->_originFileBuf + lineInfo._offset;
            }
            if (lineInfo._mem_mode == LINE_MEM_MODE_SHARED) {
                return reinterpret_cast<SharedLineText*>(lineInfo._line_data)->MutableRawBase();
            }
            if (lineInfo._line_data == nullptr) {
                return gEmptyLineBuffer;
            }
            return lineInfo._line_data;
        }
        else {
            BufferLine* p = lineInfo._p_buffer_line;
            if (p->_shared != nullptr) {
                return p->_shared->MutableRawBase();
            }
            return p->_data;
        }

        return nullptr;
    }

    bool TextLine::GetStatus(int nStatus)
    {
        return !!(LineInfo()._status& nStatus);
    }

    void TextLine::SetStatus(int nStatus, BOOL set)
    {
        if (set) {
            LineInfo()._status |= nStatus;
        }
        else {
            LineInfo()._status &= ~nStatus;
        }
    }

    void TextLine::SetLogicLines(int lines)
    {
        auto& lineItem = LineInfo();

        int logicLineDiff = 0;

        if (IsVisiable()) {
            logicLineDiff = lines - lineItem.GetSubLines();
        }

        LineInfo().SetSubLines(lines);
        if (logicLineDiff != 0) {
            EditorRBTreeDelta delta;
            delta._logicLines += logicLineDiff;
            _textTree->UpdateLineMetadata(_currentNode, delta);
        }
    }

    void TextLine::SetVisiable(bool visiable)
    {
        auto& lineItem = LineInfo();

        int logic_line_count = lineItem.GetSubLines();
        int logicLineDiff = 0;

        if (visiable && (lineItem._status & TEXTLINE_STATE_HIDE)) {
            SetStatus(TEXTLINE_STATE_HIDE, FALSE);
            logicLineDiff = logic_line_count;

        }
        else if (!visiable && !(lineItem._status & TEXTLINE_STATE_HIDE)) {
            SetStatus(TEXTLINE_STATE_HIDE, TRUE);
            logicLineDiff = -logic_line_count;
        }

        if (logicLineDiff != 0) {
            EditorRBTreeDelta delta;
            delta._logicLines += logicLineDiff;
            _textTree->UpdateLineMetadata(_currentNode, delta);
        }
    }

    void TextLine::SetSublines(int lines)
    {
        auto& lineItem = LineInfo();
        int logicLineDiff = 0;

        if (lineItem.IsVisiable()) {
            logicLineDiff = lines - lineItem.GetSubLines();
        }

        if (IsBufLine())
        {
            lineItem._len = lines;
        }

        if (logicLineDiff != 0) {
            EditorRBTreeDelta delta;
            delta._logicLines += logicLineDiff;
            _textTree->UpdateLineMetadata(_currentNode, delta);
        }
    }

    bool TextLine::Init(unsigned char* buf, int len)
    {
        TextLineTrait* pTait = GetTextLineTait();
        if (Init(len)) {
            unsigned char* lineBuf = Buffer();
            if (lineBuf) {
                memcpy(lineBuf, buf, len);
                return true;
            }
        }

        return false;
    }

    bool TextLine::Init(int len)
    {
        TextLineTrait* pTait = GetTextLineTait();
        auto& lineItem = LineInfo();
        if (len <= MAX_BLOCK_LINE_LEN) {
            int poolNeedLen = len + pTait->_len_head_pad;
            ;
            if (lineItem._line_data = (unsigned char*)pTait->_pMemPool->malloc_buffer(poolNeedLen)) {

                lineItem._mem_mode = LINE_MEM_MODE_POOL;
                lineItem._len = len;
                lineItem._status = TEXTLINE_STATE_NORMAL_ITEM;
                return true;
            }
        }
        else {
            void* pBuffer = pTait->_pMemPool->malloc_buffer(sizeof(BufferLine));
            BufferLine* p = new (pBuffer) BufferLine(&lineItem);
            p->Init();
            p->ReserveLength(pTait, len);
            p->_len = len;
            lineItem._p_buffer_line = p;
            return true;
        }
        return false;
    }

    bool TextLine::Delete(int pos, int len)
    {
        DeleteLongLinePosCache();

        TextLineTrait* pTait = GetTextLineTait();
        int oldLen = GetLength();
        ReserveSpace(GetLength(), true);
        auto& lineItem = LineInfo();
        bool bRet = false;
        if (!lineItem.IsBufLine()) {
            BufferLine bufferLine;
            GetBufferLine(bufferLine);
            if (bufferLine.Delete(pTait, pos, len)) {
                lineItem.SetLength(bufferLine._len);
                bRet = true;
            }
        }
        else {
            bRet = lineItem._p_buffer_line->Delete(pTait, pos, len);
        }

        if (bRet) {
            int byteDelta = GetLength() - oldLen;
            if (byteDelta != 0) {
                EditorRBTreeDelta delta;
                delta._byteOffset = byteDelta;
                _textTree->UpdateLineMetadata(_currentNode, delta);
            }
        }
        return bRet;
    }

    int TextLine::DeleteText(int fromCol, int toCol)
    {
        if (fromCol == toCol) {
            return 0;
        }
        TextLineTrait* pTait = GetTextLineTait();

        LineIterator line_iter(this);

        line_iter.GotoChPos(fromCol);
        int pos1 = (int)line_iter.StrPos();
        int pos2 = GetLength();

        if (toCol >= 0) {
            line_iter.GotoChPos(toCol);
            pos2 = (int)line_iter.StrPos();
        }

        Delete(pos1, pos2 - pos1);
        return pos2 - pos1;
    }

    void TextLine::DeleteLine()
    {
        /*int logic_line_count = LogicLines();
         blok_list->_logicLines -= logic_line_count;

         BlockLineItem lineItem = ItemValue();
         blok_list->DeleteElements(*this,1);
         Free(&blok_list->_trait, lineItem);*/
    }

    int TextLine::GetText(int fromCol, int toCol, unsigned char* pText)
    {
        LineIterator line_iter(this);

        line_iter.GotoChPos(fromCol);
        int pos1 = (int)line_iter.StrPos();
        int pos2 = GetLength();

        if (toCol >= 0) {
            line_iter.GotoChPos(toCol);
            pos2 = (int)line_iter.StrPos();
        }

        memcpy(pText, line_iter._start + pos1, pos2 - pos1);
        return pos2 - pos1;
    }

    void TextLine::GetBufferLine(BufferLine& bufferLine)
    {
        auto& lineInfo = LineInfo();

        if (!lineInfo.IsBufLine()) {
            bufferLine._data = RawBuffer();
            bufferLine._len = lineInfo._len;
            bufferLine._head = &lineInfo;
        }
        else {
            bufferLine = *lineInfo._p_buffer_line;
        }
    }

    BufferLine* TextLine::GetBufferLineRef()
    {
        auto& lineInfo = LineInfo();

        if (lineInfo.IsBufLine()) {
            return lineInfo._p_buffer_line;
        }

        return nullptr;
    }

    p_line_wrap_info* TextLine::GetWrapperInfo()
    {
        auto& lineInfo = LineInfo();
        if (!lineInfo.IsBufLine()) {
            return nullptr;
        }

        return lineInfo._p_buffer_line->GetWrapperInfo();
    }

    bool TextLine::GotoLine(int line, bool computerLogicLine)
    {
        return _textTree->GotoLine(line, computerLogicLine, *this);
    }

    bool TextLine::GotoLogicLine(int line)
    {
        return _textTree->GotoLogicLine(line, *this);
    }

    bool TextLine::IsEndWithEnter()
    {
        int len = GetLength();
        if (len > 0) {
            return fast_isenter(*(Buffer() + len - 1));
        }
        return false;
    }

    void TextLine::RegenHttplinkInfo()
    {
        if (IsBufLine())
        {
            auto& lineInfo = LineInfo();
            if (lineInfo.IsBufLine()) {
                lineInfo._p_buffer_line->DeleteCommonExLineItem(_textTree->GetLineTrait(), TEXT_LINE_EX_HTTPLINK);
            }
        }

        int len = GetLength();
        if (len > 0)
        {
            auto pOrgText = Buffer();
            auto pText = pOrgText;

            int urlStartPos = -1;
            int pos = 0;
            std::vector<std::pair<size_t, size_t>> urls;
            for (; pos < len;) {
                if (urlStartPos > 0 && fast_is_not_http(*pText))
                {
                    urls.emplace_back(urlStartPos, pos - urlStartPos);
                    urlStartPos = -1;
                }
                if (inline_fast_is_edit_control(*pText)) {
                    switch (*pText) {
                    case '\x0d':
                    case '\x0a':
                        if (urlStartPos >= 0)
                        {
                            urls.emplace_back(urlStartPos, pos - urlStartPos);
                            urlStartPos = -1;
                        }
                        break;
                    case 'h':
                    case 'H':
                        if (urlStartPos < 0 && pos + 7 < len /*&& (pos == 0 || *(pText - 1) == ' ')*/)
                        {
                            if ((pText[1] == 't' || pText[1] == 'T')
                                && (pText[2] == 't' || pText[2] == 'T')
                                && (pText[3] == 'p' || pText[3] == 'P')
                                )
                            {
                                int offset = 4;
                                if (pText[offset] == 's' || pText[offset] == 'S')
                                {
                                    offset++;
                                }
                                if (pText[offset] == ':' && pText[offset + 1] == '/' && pText[offset + 2] == '/')
                                {
                                    urlStartPos = pos;
                                    offset += 1;
                                    pos += offset;
                                    pText += offset;
                                }
                            }
                        }
                        break;
                    }
                }
                pos++;
                pText++;
            }
            if (urlStartPos >= 0)
            {
                urls.emplace_back(urlStartPos, pos - urlStartPos);
                urlStartPos = -1;
            }

            if (urls.size() > 0) {
                int len = sizeof(p_line_wrap_item) * urls.size() + sizeof(p_line_wrap_info) + sizeof(p_ex_line_item) - 4;
                auto pExLine = (p_ex_line_item*)_textTree->GetMemPool()->malloc_buffer(len);
                auto wrap_info = (p_line_wrap_info*)pExLine->data;
                wrap_info->line_count = urls.size();

                int currentStrPos = 0;
                int currentChPos = 0;

                for (int i = 0; i < urls.size(); i++)
                {
                    wrap_info->wrap_item[i].start_str_pos = urls[i].first;
                    wrap_info->wrap_item[i].str_len = urls[i].second;

                    currentChPos += utf8_ch_number(pOrgText + currentStrPos, urls[i].first - currentStrPos);
                    currentStrPos += urls[i].first - currentStrPos;
                    wrap_info->wrap_item[i].start_char_pos = currentChPos;
                }

                BufferLine* p = ConvertToBufferLine();
                if (nullptr != p)
                {
                    p->AddExLineItem(pExLine, TEXT_LINE_EX_HTTPLINK);
                }
            }
        }
    }

    bool TextLine::IsWrappered()
    {
        auto& lineInfo = LineInfo();
        if (!lineInfo.IsBufLine()) {
            return false;
        }
        return (lineInfo._p_buffer_line->FindExLineItem(TEXT_LINE_EX_WRAPPERINFO) != nullptr);
    }

    bool TextLine::IsCollapsed()
    {
        auto& lineInfo = LineInfo();
        if (lineInfo.IsCollapsed()) {
            return true;
        }

        if (lineInfo.IsBufLine()) {
            return (lineInfo._p_buffer_line->FindExLineItem(TEXT_LINE_EX_COLLAPSE) != nullptr);
        }
        return false;
    }

    bool TextLine::CanCollapse()
    {
        return LineInfo().CanCollapse();
    }

    int TextLine::StrPos(int col)
    {
        LineIterator line_iter(this);
        if (line_iter.GotoChPos(col))
        {
            return (int)line_iter.StrPos();
        }
        return -1;
    }

    BufferLine* TextLine::ConvertToBufferLine()
    {
        BufferLine* p = nullptr;
        if (!IsBufLine()) {
            auto& lineInfo = LineInfo();
            void* pBuffer = GetLineTrait()->_pMemPool->malloc_buffer(sizeof(BufferLine));
            p = new (pBuffer) BufferLine(&lineInfo);
            p->_data = RawBuffer();
            p->_len = lineInfo._len;
            if (lineInfo._mem_mode == LINE_MEM_MODE_SHARED) {
                p->_shared = reinterpret_cast<SharedLineText*>(lineInfo._line_data);
            }
            p->_head->_status &= ~TEXTLINE_STATE_NORMAL_ITEM;
            lineInfo._p_buffer_line = p;
            p->_head->_len = 1;
        }
        else
        {
            p = LineInfo()._p_buffer_line;
        }
        return p;
    }

    SharedLineText* TextLine::MakeShareable()
    {
        TextLineTrait* pTait = GetTextLineTait();
        auto& lineInfo = LineInfo();

        if (lineInfo.IsBufLine()) {
            BufferLine* p = lineInfo._p_buffer_line;
            if (p->_shared != nullptr) {
                return p->_shared;
            }
            if (lineInfo._mem_mode != LINE_MEM_MODE_POOL) {
                return nullptr;  // mapping-backed: shareable by offset, no object
            }
            SharedLineText* s =
                SharedLineText::Create(pTait->_pMemPool, pTait->_len_head_pad,
                                       p->_data + pTait->_len_head_pad, p->_len, p->_len);
            if (s == nullptr) {
                return nullptr;
            }
            p->_shared = s;
            p->_data   = s->MutableRawBase();
            lineInfo._mem_mode = LINE_MEM_MODE_SHARED;
            return s;
        }

        if (lineInfo._mem_mode == LINE_MEM_MODE_SHARED) {
            return reinterpret_cast<SharedLineText*>(lineInfo._line_data);
        }
        if (lineInfo._mem_mode != LINE_MEM_MODE_POOL) {
            return nullptr;  // mapping-backed
        }
        SharedLineText* s = SharedLineText::Create(
            pTait->_pMemPool, pTait->_len_head_pad, Buffer(), lineInfo._len, lineInfo._len);
        if (s == nullptr) {
            return nullptr;
        }
        lineInfo._line_data = reinterpret_cast<unsigned char*>(s);
        lineInfo._mem_mode  = LINE_MEM_MODE_SHARED;
        return s;
    }

    int TextLine::EnterLen()
    {
        int ret = 0;
        int len = GetLength();
        if (len > 0) {
            unsigned char* p = Buffer();
            if (fast_isenter(*(p + len - 1))) {
                ret++;
                if (len > 1 && fast_isenter(*(p + len - 2))) {
                    ret++;
                }
            }
        }
        return ret;
    }
} // namespace editor_model