#include "stdafx.h"
#include <sstream>
#ifdef WIN32
char* ZwReportSysTemError()
{
  static char buffer[4096];
  ZwSystemErrorInfo(buffer,4096);

  return buffer;
}


void MyAssert(const char *mesg, const char *file, int line)
{
  printf("%s, %s, %d\n", mesg, file, line); 
  /*if (!IsDebuggerPresent())
  {
    ZwStringA text;
    text.Format("%s, %s, %d\n", mesg, file, line);
    MessageBoxA(NULL, text.GetBuffer(), "error assert failed!", MB_OK);
  }*/
 
  intptr_t a = 0;    
  char* p =(char*)a;
  *p = 'f';
  //abort();
}

#endif