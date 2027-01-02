#include "stdafx.h"
#include "ZwExScanf.h"
#include "ZwExScanfWrapper.h"

intptr_t ExScanfA(const char* szStr, char* pszFormat, ... )
{
  intptr_t nRet = -1;
  va_list args;
  va_start(args, pszFormat);
  ZwExScanf<char> ex_scanf;
  nRet = ex_scanf.do_scanf(szStr,pszFormat,args);
  va_end(args);

  return nRet;
}

BOOL Test_ExScanfA()
{
  //int nTmp = 0;
  BOOL bRet = FALSE;

  do 
  {
    //ExScanfA("ssss12233fdfd","ssss%s(^[a-c|c-d|a-z])fdfd",tttt); //%s(^[a-c|c-d|a-z])
    //if (strcmp(tttt,"12233") != 0) break;

    //ExScanfA("ssss12233fdfd","ssss%s([0-9])fdfd",tttt); //ssss%s([0-9])
    //if (strcmp(tttt,"12233") != 0) break;

    //ExScanfA("ssss12233fdfd","ssss%3sfdfd",tttt);       //%3s
    //if (strcmp(tttt,"122") != 0) break;

    //ExScanfA("ssss12233fdfd","ssss%c",&nTmp);           //%c
    //if (nTmp != '1') break;

    //ExScanfA("ssss12233fdfd","ssss%dfdfd",&nTmp);       //%d
    //if (nTmp != 12233) break;

    //ExScanfA("ssss12233fdfd","ssss%3d",&nTmp);          //%3d
    //if (nTmp != 122) break;

    bRet = TRUE;
  } while (0);
  
  return bRet;
}