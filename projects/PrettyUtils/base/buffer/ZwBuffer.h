#ifndef __ZWBUFFER_2121313_H__
#define __ZWBUFFER_2121313_H__

class ZwBuffer
{
public:
  ZwBuffer()
  {
  }
  ZwBuffer(int len)
  {
    _buffer_len = len;
    _pData = (char*)malloc(_buffer_len);
    if (nullptr != _pData) {
      _pData[_buffer_len - 1] = 0;
    }
  }
  ~ZwBuffer()
  { 
    if (!_bAttach) SAFE_FREE (_pData);
  }

  void Reset(int size = 0)
  {
    if (_bAttach)
    {
      _buffer_len = 0;
      _pData = NULL;

    }
    if (_buffer_len < size)
    {
      SAFE_FREE (_pData);

      _buffer_len = size;
      _pData = (char*)malloc(_buffer_len);
    }
    _write_pos = 0;
    _read_pos = 0;
    _bAttach = false;
    _write_pos = 0;
  }

  int write_ptr(void* buf,int len)
  {
    int nRet = len;

    if (nRet < 0)  nRet = (int)strlen((char*)buf) + 1;
   
    if (_write_pos + nRet > _buffer_len) nRet = _buffer_len - _write_pos;

    memcpy((char*)_pData + _write_pos,buf,nRet);
    _write_pos += nRet;

    return nRet;
  }

  void SetWritePos(int pos)
  {
     _write_pos = pos;
  }

  int Read(void** buf,int len)
  {
    int nRet = len;

    if (_buffer_len - _read_pos < len) 
    {
      nRet = _buffer_len - _read_pos;
    }
    if (nRet > 0) *buf = &_pData[_read_pos];
    
    _read_pos += nRet;

    return nRet;
  }

  void SetPosValue(int pos,unsigned value,int len)
  {
    if (pos <= _write_pos)
    {
      if (len == 4)
      {
        *(unsigned int*)&_pData[pos] = value; 
      }
      else if (len == 2)
      {
        *(unsigned short*)&_pData[pos] = value; 
      }
      else if (len == 1)
      {
        *(unsigned char*)&_pData[pos] = value; 
      }
    }
  }

  int Write(unsigned value,int len)
  {
    if (len == 4)
    {
       *(unsigned int*)&_pData[_write_pos] = value; 
       _write_pos += 4;
    }
    else if (len == 2)
    {
      *(unsigned short*)&_pData[_write_pos] = value; 
      _write_pos += 2;
    }
    else if (len == 1)
    {
      *(unsigned char*)&_pData[_write_pos] = value; 
      _write_pos += 1;
    }

    return 0;
  }
  
  int Read(int len = 4)
  {
    int ret = 0;
    if (IsReadEnd()) return ret;
    if (len == 4)
    {
      ret = *(unsigned int*)&_pData[_read_pos]; 
      _read_pos += 4;
    }
    else if (len == 2)
    {
     ret = *(unsigned short*)&_pData[_read_pos];
      _read_pos += 2;
    }
    else if (len == 1)
    {
     ret = *(unsigned char*)&_pData[_read_pos] ;
      _read_pos += 1;
    }

    return ret;
  }

  void Attach(void* buf,int len,BOOL bCopy)
  {
    if (!bCopy)
    { 
      Reset();
      _pData = (char*)buf;
      _buffer_len = len;
      _write_pos = 0;
      _read_pos = 0;
      _bAttach = TRUE;
    }
    else
    {
      Reset(len);
      write_ptr(buf,len);
    }
    
  }
  BOOL IsReadEnd()
  {
    return _read_pos >= _buffer_len;
  }

  unsigned Len(){return _write_pos;}
  
  char* GetData(int pos = 0){return _pData + pos;}
  int   GetLength(){return _write_pos;}
  char* _pData = nullptr;
  int   _write_pos = 0;
  int   _read_pos = 0;
  bool  _bAttach = false;
  int   _buffer_len = 0;
};
#endif