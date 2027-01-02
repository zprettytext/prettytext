#pragma  once

#define  INFO_BLOCK_LINE_COUNT  1024
namespace editor_model
{
#pragma pack(push, 1)
  struct p_line_item_info {
    unsigned  _enter_type : 2;
    unsigned  _has_tab : 1;
    unsigned  _len : 29;
  };

  struct p_line_info {
    const unsigned char* _text;
    int       _len;
    int       _enter_type;
    int       _has_tab;
  };


  struct p_line_item_block {
    p_line_item_info _line_block[INFO_BLOCK_LINE_COUNT];
  };
#pragma pack(pop) 

  struct p_textblock;
  class ZwTextBlockList;
  class TextLineParser
  {
  public:
    TextLineParser()
    {
   
    }

    TextLineParser(const unsigned char* pText, int len)
    {
      _pTxt = pText;
      _len = len;
      _readpos = 0;
      _line_number = 0;
      _pVirtualBuf = NULL;
    }

    void Reset()
    {
      _pTxt        = NULL;
      _len         = 0;
      _readpos     = 0;
      _line_number = 0;
      SAFE_DELETE(_pVirtualBuf);
    }

    void Attach(const unsigned char* pText, int len)
    {
      _pTxt = pText;
      _len = len;
    }

    BOOL GetOneLine(p_line_info* pLineInfo);

    int  GetLineNumber() const;
    void InitVirtualBuffer(int nCapacity)
    {
      SAFE_DELETE(_pVirtualBuf);
      nCapacity = ZWSIZE_MB * ((nCapacity + ZWSIZE_MB - 1) / ZWSIZE_MB);
      _pVirtualBuf = new ZwVirtuallLinearMemBuf(nCapacity);
      UseVirtualBuffer();
    }

    void UseVirtualBuffer()
    {
      _pTxt = _pVirtualBuf->_pAddress;
      _len = (int)_pVirtualBuf->_len;
    }

    ~TextLineParser()
    {
      SAFE_DELETE(_pVirtualBuf);
    }
    const unsigned char* Data() { return _pTxt; }
    int GetLength() { return _len; }

    ZwVirtuallLinearMemBuf* _pVirtualBuf = nullptr;
    const unsigned char* _pTxt = nullptr;
    int        _len = 0;
    int            _line_number = 0;
    int            _readpos = 0;
    int            _PreLineEndPos = 0;
  };
}