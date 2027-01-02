#pragma once
class ZwClipBoard
{
public:
    ZwClipBoard(HWND hWnd)
    {
        ::OpenClipboard(hWnd);
    }
    ~ZwClipBoard()
    {
        Close();
    }
    void Close()
    {
        if (_hText) GlobalUnlock(_hText);
        ::CloseClipboard();
        _hText = nullptr;
    }
    int GetClipBoardData(wchar_t** pData)
    {
        int nRet = 0;

        if (_hText) GlobalUnlock(_hText);
        _hText = nullptr;

        if (IsClipboardFormatAvailable(CF_UNICODETEXT))
        {
            _hText = GetClipboardData(CF_UNICODETEXT);
            _pData = GlobalLock(_hText);
            if (nullptr != _pData)
            {
                *pData = (wchar_t*)_pData;
                nRet = (int)_tcsclen(*pData);
            }
        }
        else if (IsClipboardFormatAvailable(CF_TEXT))
        {
            _hText = GetClipboardData(CF_TEXT);
            _pData = GlobalLock(_hText);

            _encoder.Reset();
            if (nullptr != pData)
            {
                nRet = (int)strlen((char*)_pData);
                _encoder.AnsiToUnicode((char*)_pData, nRet - 1);
                *pData = (wchar_t*)_encoder.GetData();
                nRet = _encoder.GetEncoderDataLength();
            }
        }


        return nRet;
    }

    int GetClipBoardHtmlData(char** pUtf8Str)
    {

        UINT uHtmlFormat = RegisterClipboardFormat(L"HTML Format");
        UINT uFormat = uHtmlFormat;
        if (IsClipboardFormatAvailable(uHtmlFormat) == FALSE) return 0;


        LPTSTR    lptstr;
        _hText = GetClipboardData(uFormat);
        if (_hText != nullptr)
        {
            lptstr = (LPTSTR)GlobalLock(_hText);
            if (lptstr != nullptr)
            {

                //_encoder.Utf8ToUnicode((char*)lptstr,::GlobalSize(_hText));
                //*pData = (wchar_t*)_encoder.GetData();
                //_encoder.GetEncoderDataLength();


                *pUtf8Str = (char*)lptstr;

            }
        }


        return 0;
    }
    BOOL HasClipDataFormat(int clip_format)
    {
        return IsClipboardFormatAvailable(clip_format);

    }

    BOOL HasClipDataHtmlFormat()
    {
        UINT uHtmlFormat = RegisterClipboardFormat(L"HTML Format");
        return IsClipboardFormatAvailable(uHtmlFormat);
    }

    void CopyToClipBoard(const wchar_t* pData, int len)
    {
        wchar_t* p = GetDataLen(len);
        if (p)
        {
            memcpy(p, pData, len * sizeof(wchar_t));
            CopyToClipBoard();
        }
    }

    wchar_t* GetDataLen(int len)
    {
        _hText = GlobalAlloc(GMEM_FIXED, (len + 1) * sizeof(wchar_t));
        if (_hText)
        {
            _len = len;
            return (wchar_t*)GlobalLock(_hText);
        }
        return nullptr;
    }

    void CopyToClipBoard()
    {
        if (_hText)
        {
            EmptyClipboard();
            SetClipboardData(CF_UNICODETEXT, _hText);
            GlobalUnlock(_hText);
            _hText = nullptr;
        }
    }
private:
    HANDLE    _hText = nullptr;
    ZwEncoder _encoder;
    void* _pData = nullptr;
    int       _len = 0;
};