#pragma once
#include <utility>
#define  ZwBaseBuffer_DefaultSize 128

class PrettyConstBuffer
{
public:
  const char* CharData() const { return _pData; }
  const unsigned char* UCharData() const { return (unsigned char*)_pData; }
  int Size() const { return _len; }
  PrettyConstBuffer() = default;
  PrettyConstBuffer(const void* data, int len)
  {
    Attach(data, len);
  }
  void Attach(const void* data, int len)
  {
    _len   = len;
    _pData = (char*)data;
  }

  operator const char* () const { return _pData; }
  operator const void* () const { return _pData; }
  operator const unsigned char* ()   const { return (unsigned char*)_pData; }
  char operator[](int nIndex) const { return _pData[nIndex]; }
  const char& operator[](int nIndex) { return _pData[nIndex]; }

protected:
  const char* _pData = nullptr;
  int   _len = 0;
};

class PrettyBuffer
{
public:
  static void SwapBaseBuffer(PrettyBuffer& buffer1, PrettyBuffer& buffer2)
  {
    PrettyBuffer tmpBuffer = std::move(buffer1);
    buffer1 = std::move(buffer2);
    buffer2 = std::move(tmpBuffer);
  }
public:
  PrettyBuffer(const PrettyBuffer&) = delete;
  PrettyBuffer& operator=(const PrettyBuffer&) = delete;

  char* CharData() const noexcept 
  { 
    return _pData; 
  }
  unsigned char *UCharData() const noexcept 
  { 
    return (unsigned char *)_pData;
  }
  wchar_t *WCharData() const noexcept 
  { 
    return (wchar_t *)_pData; 
  }

  int Size() const { return _len; }
  void SetSize(int bufSize) { _len = bufSize; }

  operator char* () const { return _pData; }
  operator void* () const { return _pData; }
  operator unsigned char* ()   const { return (unsigned char*)_pData; }
  operator PrettyConstBuffer()   const {return PrettyConstBuffer(_pData, _len); }
  //operator ZwNomalBuffer()   const {return ZwNomalBuffer(_pData, _len); }
  char operator[](int nIndex) const { return _pData[nIndex]; }
  char& operator[](int nIndex) { return _pData[nIndex]; }

  bool Init(int len = 0, int zeroFill = 1)
  {
    DeInit();
    _pData = _cacheBuf;
   
    if (len > ZwBaseBuffer_DefaultSize) {
      _pData = (char *)malloc(len);
      if (!_pData)
        return false;
      _len = len;
    } else {
      _len = len;
    }

    if (zeroFill && _pData && _len > 0) {
      memset(_pData, 0x00, _len);
    }

    return _pData != nullptr;
  }

  void SetOwnerBuffer(void* data, int len)
  {
    Init(0, FALSE);
    _len = len;
    _pData = (char*)data;
  }

  void SetBinary(int pos,const void* data, int len)
  {
    if (nullptr == data || pos + len > _len) {
      return;
    }

    if (_pData)
    {
      memcpy_s(_pData + pos, len, data, len);
    }
  }

  void Init(const void *data, int len)
  {
    if (nullptr == data) {
      return;
    }

    Init(len, FALSE);
    if (_pData) {
      memcpy_s(_pData, len, data, len);
    }
  }

  void SetInt(int pos,int val)
  {
    if (nullptr == _pData || pos + sizeof(val) > _len) {
      return;
    }
    *(int*)(_pData + pos) = val;
  }

  bool IsUseInnerBuffer()
  {
    return  _pData == _cacheBuf;
  }

  void DeInit()
  {
    if (!_pData) return;
   
    if (!IsUseInnerBuffer())
    {
      free(_pData);
    }
    _len = 0;
    _pData = NULL;
  }

  PrettyBuffer(const void* data, int len)
  {
    SetBuffer(data, len);
  }

  void SetBuffer(const void* data, int len)
  {
    Init(len);
    if (_pData) {
      memcpy_s(_pData, len, data, len);
    }
  }

  PrettyBuffer(const PrettyConstBuffer &constBuffer):PrettyBuffer(constBuffer.CharData(),constBuffer.Size())
  {
    
  }

  PrettyBuffer()
  {
    Init();
  }

  PrettyBuffer(int len)
  {
    Init(len);
  }

  void MoveFrom(PrettyBuffer& src)
  {
    if (src.IsUseInnerBuffer())
    {
      Init(src._len);
      if (!_pData) {
        return;
      }
      memcpy_s(_pData, ZwBaseBuffer_DefaultSize, src._pData, src._len);
    }
    else
    {
      _pData = src._pData;
      src._pData = nullptr;
      _len = src._len;
    }
    src.DeInit();
  }

  PrettyBuffer(PrettyBuffer&& src) {
    MoveFrom(src);
  }


  PrettyBuffer& operator=(PrettyBuffer&& src)
  {
    DeInit();
    MoveFrom(src);
    return *this;
  }

  ~PrettyBuffer()
  {
    DeInit();
  }
  void Clear()
  {
    DeInit();
  }

private:
  char *_pData  = nullptr;
  int _len = 0;
  char _cacheBuf[ZwBaseBuffer_DefaultSize];
};
