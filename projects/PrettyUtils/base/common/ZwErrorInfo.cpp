#include "stdafx.h"
#include "ZwWinTls.h"
#include "ZwErrorInfo.h"

typedef struct _tagThreadErrorInfo
{
  unsigned thread_id;
  ZwWinTls<int> tls_error;
}p_thread_err_info;

typedef struct _tagZwErrorInfo
{
  ZWERROR_CODE error_code;
  char         error_info[128];
}ZWERRORINFO;



static ZWERRORINFO error_info[] = 
{
  {ZWERR_PATH_NON_EXIST,"path is not exist"}
  ,{ZWERR_NOSUPPORT_FILETYPE,"file type is not support"}
  ,{ZWERR_OPENFILE_FAIL,"file open failed"}
};

static ZwItemList<p_thread_err_info> thread_err_list;
static ZwMutex  err_op_lock;





void ZwTlsSetLastError(intptr_t err_code)
{
  unsigned thread_id = GetCurrentThreadId();
  BOOL bFind = FALSE;
  err_op_lock.lock();
  for (p_thread_err_info* p = thread_err_list.GetFirstItem();p != NULL;
    p = thread_err_list.GetNextItem(p))
  {
    if (thread_id == p->thread_id)
    {
      p->tls_error.SetValue(reinterpret_cast <LPVOID>(err_code));
      bFind = TRUE;
      break;
    }
  }
  if (!bFind)
  {
    p_thread_err_info* p = thread_err_list.NewAndAddItem();
    p->thread_id = thread_id;
    p->tls_error.SetValue(reinterpret_cast <LPVOID>(err_code));
  }
  err_op_lock.unlock();
}

intptr_t ZwTlsGetLastError()
{
  intptr_t err_code = 0;
  unsigned thread_id = GetCurrentThreadId();

  err_op_lock.lock();
  for (p_thread_err_info* p = thread_err_list.GetFirstItem();p != NULL;
    p = thread_err_list.GetNextItem(p))
  {
    if (thread_id == p->thread_id)
    {
      err_code = (intptr_t)p->tls_error.GetValue();
      break;
    }
  }
  err_op_lock.unlock();

  return err_code;
}

const char* ZwTlsGetLastErrorInfoA()
{
   intptr_t err_code = ZwTlsGetLastError();
   const char*pRet = ZwGetErrorInfoA(err_code);

   return pRet;
}

const wchar_t* ZwTlsGetLastErrorInfoW(wchar_t* buffer,int buffer_len)
{
  const char* pRet = ZwTlsGetLastErrorInfoA();
  ZWASSERT(buffer != NULL && buffer_len > 0);

  ZwEncoder encoder;

  encoder.AnsiToUnicode(pRet,(int)(strlen(pRet) + 1));
  if (buffer_len > encoder.GetEncoderDataLength())
  {
    memcpy(buffer,encoder.GetData(),encoder.GetEncoderDataLength()*sizeof(wchar_t));
  }
  else
  {
    memcpy(buffer,encoder.GetData(),(buffer_len - 1)*sizeof(wchar_t));
    buffer[buffer_len - 1] = '\0';
  }
  
  return buffer;
}


const wchar_t* ZwGetErrorInfoW(intptr_t err_code,wchar_t* buffer,int buffer_len)
{
  const char* pRet = ZwGetErrorInfoA(err_code);
  ZWASSERT(buffer != NULL && buffer_len > 0);

  ZwEncoder encoder;

  encoder.AnsiToUnicode(pRet,(int)(strlen(pRet) + 1));
  if (buffer_len > encoder.GetEncoderDataLength())
  {
    memcpy(buffer,encoder.GetData(),encoder.GetEncoderDataLength()*sizeof(wchar_t));
  }
  else
  {
    memcpy(buffer,encoder.GetData(),(buffer_len - 1)*sizeof(wchar_t));
    buffer[buffer_len - 1] = '\0';
  }

  return buffer;
}


const char* ZwGetErrorInfoA(intptr_t err_code)
{
  const char* pRet = 0;
  intptr_t err_offset = 0;

  switch(err_code)
  {
  case 0:
    pRet =  "no error";
    break;
  case -1:
    pRet = "unknow error";
    break;
  default:
    err_offset = err_code - ZWERR_PATH_NON_EXIST;
    if (err_offset > sizeof(error_info)/sizeof(ZWERRORINFO))
    {
      pRet = "unknow error";
    }
    else
    {
      pRet = error_info[err_offset].error_info;
    }
    break;
  }

  return pRet;
}

#ifdef WIN32
void ZwSystemErrorInfo(char* buffer, int len)
{
  FormatMessageA(
    //FORMAT_MESSAGE_ALLOCATE_BUFFER |
    FORMAT_MESSAGE_FROM_SYSTEM |
    FORMAT_MESSAGE_IGNORE_INSERTS,
    NULL,
    GetLastError(),
    MAKELANGID(LANG_NEUTRAL,SUBLANG_DEFAULT), //Default language
    buffer,
    len,
    NULL
    );
}
#endif
