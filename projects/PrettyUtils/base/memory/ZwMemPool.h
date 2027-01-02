#pragma  once

#define SAFE_FREE_POOL(p,b) do{(p)->free_buffer(b);(b)=NULL;}while(0)
PRETTYTEXT_API void  ZwMemPoolFree(void* p,void* pUserData);
class PRETTYTEXT_CLASS ZwMemPool 
{
public:
  virtual void *realloc_buffer(void *buf,int exLength,BOOL bCopy,int nCopyLen) = 0;
  virtual void *malloc_buffer(int len,BOOL bZeroInit = TRUE) = 0;
  virtual void  free_buffer(void *buf) = 0;
  virtual ~ZwMemPool(){}
};

//inline int _getBufferPreLen()
//{
//  return 4;
//}
//inline int _getBufferLen(void *buf)
//{
//  return *((int *)((unsigned char *)buf - _getBufferPreLen()));
//}
//inline int _getValidBufferLen(void *buf)
//{
//  return _getBufferLen(buf);
//}
class ZwSystemMemPool : public ZwMemPool
{
  public:
  ZwSystemMemPool() {}

  virtual void *realloc_buffer(void *buffer, int exLength, BOOL bCopyData, int nCopyLen)
  {
    char *pRet = (char *)malloc_buffer(exLength);
    if (pRet && bCopyData) {
      memcpy(pRet, buffer, nCopyLen);
    }
    free_buffer(buffer);
    return pRet;
  }
  unsigned char *extern_buffer(unsigned char *buffer, int exLength)
  {
    // return (unsigned char*)realloc(buffer,exLength);
    return NULL;
  }

  virtual void *malloc_buffer(int len, BOOL bZeroInit = TRUE)
  {
    int init_len = len;
    len += 4;
    int pad    = (((len + 7) >> 3) << 3) - len;
    char *pRet = (char *)malloc((((len + 7) >> 3) << 3));

    if (pRet) {
      pRet += pad;
      *(int *)pRet = init_len;
      pRet += 4;
      if (bZeroInit)
        memset(pRet, 0, init_len);
    }

    return pRet;
  }

  virtual void free_buffer(void *buf)
  {
    if (buf) {
      char *pRet = (char *)buf - 4;
      int len    = *(int *)pRet + 4;
      int pad    = (((len + 7) >> 3) << 3) - len;
      pRet -= pad;
      free(pRet);
    }
  }

  void Reset() {}
  ~ZwSystemMemPool() {}
};
