#include "stdafx.h"
#include "FileContentSearchSegHelp.h"

namespace editor_app
{
    FileContentSearchSegHelp::FileContentSearchSegHelp(char* pFileData, int len, int searchStrLen)
    {
        _start_pos = -1;
        _end_pos = -1;
        _cache_pos = -1;
        _occur_count = 0;
        _file_data = pFileData;
        _len = len;
        _searchStrLen = searchStrLen;
    }

    BOOL FileContentSearchSegHelp::AddPosition(int pos)
    {
        return  _addPosition(pos);
    }

    void FileContentSearchSegHelp::OutputResult()
    {
        _start_pos = -1;
        _end_pos = -1;
        _prev_pos = -1;
        _occur_count = 0;
        if (_cache_pos >= 0)
        {
            _addPosition(_cache_pos);
        }
    }

    unsigned char* FileContentSearchSegHelp::GetData()
    {
        return (unsigned char*)(&_file_data[_start_pos]);
    }

    int FileContentSearchSegHelp::GetLength()
    {
        return  _end_pos - _start_pos;
    }

    BOOL FileContentSearchSegHelp::HasPosition()
    {
        BOOL bRet = FALSE;

        if (_start_pos >= 0)
        {
            while (1)
            {
                if (fast_isenter(_file_data[_end_pos]) || _end_pos - _start_pos > _maxLineLen || _end_pos >= _len - 1)
                {
                    bRet = TRUE;
                    break;
                }
                _end_pos++;
            }
        }

        return bRet;
    }

    BOOL FileContentSearchSegHelp::_addPosition(int pos)
    {
        BOOL bRet = FALSE;

        if (_start_pos < 0)
        {
            _start_pos = pos;
            _end_pos = _start_pos + _searchStrLen;
            int count = 40;
            while (true)
            {
                if (count < 0 || _start_pos == _prev_pos)
                {
                    _start_pos++;
                    /*while(_start_pos < pos)
                    {
                      if (fast_issapce(_file_data[_start_pos]))
                      {
                        _start_pos++;
                        break;
                      }
                      _start_pos++;
                    }*/
                    break;
                }

                if (fast_isenter(_file_data[_start_pos]))
                {
                    _start_pos++;
                    break;
                }

                if (_start_pos == 0)
                {
                  break;
                }
                count--;
                _start_pos--;
            }
            _prev_pos = pos + _searchStrLen;
        }
        else
        {
            while (_end_pos < pos + _searchStrLen)
            {
                if (fast_isenter(_file_data[_end_pos]) || _end_pos - _start_pos > _maxLineLen)
                {
                    _cache_pos = pos; //本次不处理，先缓存起来
                    bRet = TRUE;
                    break;
                }
                _end_pos++;

            }
            if (!bRet) _prev_pos = pos + _searchStrLen;
        }

        if (!bRet) _occur_count++;


        return bRet;
    }
}