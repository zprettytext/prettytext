#pragma once
class PRETTYTEXT_CLASS ZwThread
{
public:
	ZwThread(const char *Name):_name(Name)
	{
		m_hThread = 0;
		
	}
	void Wait()
	{
		if (m_hThread != 0)
		{
			WaitForSingleObject(m_hThread,-1);
		}
		m_hThread = 0;
	}

  inline BOOL IsRun()
  {
    return m_hThread != 0;
  }
  /*inline void Stop()
  {
    _bRun = false;
  }*/

  void Close()
  {
    if (m_hThread != 0) 
    {
      CloseHandle(m_hThread);
      m_hThread = 0;
    }
  }

public:
  HANDLE	   m_hThread = nullptr;
  DWORD        _threadId = 0;
  std::string  _name;
};

template<class ret_type>
class ZwThread0:public ZwThread
{
public:
	ZwThread0(const char *Name,ret_type (*pfun)(void )):ZwThread(Name)
	{
		_callbackfun.bindfun(pfun);
	}
	template<class obj_type>
	ZwThread0(const char *Name,obj_type* pclass, ret_type (obj_type::*pmemfun)(void)):ZwThread(Name)
	{
		_callbackfun.bindfun(pclass,pmemfun);
	}
	~ZwThread0()
	{
		Wait();
	}
	static DWORD  WINAPI  ZwThreadProc(LPVOID lpParam)
	{
		ZwThread0<ret_type> *pThis = (ZwThread0<ret_type>*)lpParam;
		pThis->_threadId = GetCurrentThreadId();
		SetThreadName(GetCurrentThreadId(),pThis->_name.c_str());
		pThis->CallUserFun();
		return 0;
	}
	void Run()
	{
    ZWASSERT(m_hThread == 0);
		m_hThread = ::CreateThread(NULL,0,ZwThreadProc,(void*)this,0,&_threadId);
    ZWASSERT(m_hThread != 0);
	}
	void CallUserFun()
	{
		_callbackfun.callfun();
    Close();
	}
private:
	zwbind0<ret_type> _callbackfun;
};

template<class ret_type,class arg1_type>
class PRETTYTEXT_CLASS ZwThread1:public ZwThread
{
public:
	ZwThread1(const char *Name,ret_type (*pfun)(arg1_type )):ZwThread(Name)
	{
		_callbackfun.bindfun(pfun);
	}
	template<class obj_type>
	ZwThread1(const char *Name,obj_type* pclass, ret_type (obj_type::*pmemfun)(arg1_type)):ZwThread(Name)
	{
		_callbackfun.bindfun(pclass,pmemfun);
	}
	~ZwThread1()
	{
		Wait();
	}
	static DWORD  WINAPI  ZwThreadProc(LPVOID lpParam)
	{
		ZwThread1<ret_type,arg1_type> *pThis = (ZwThread1<ret_type,arg1_type>*)lpParam;
        pThis->_threadId = GetCurrentThreadId();
	    //SetThreadName(GetCurrentThreadId(),pThis->_name.c_str());
		pThis->CallUserFun();
		return 0;
	}
	void Run(arg1_type arg1)
	{
    ZWASSERT(m_hThread == 0);
		m_arg1 = arg1;
		m_hThread = ::CreateThread(NULL,0,ZwThreadProc,(void*)this,0,NULL);
    ZWASSERT(m_hThread != 0);
	}
	void CallUserFun()
	{
    _callbackfun.callfun(m_arg1);
    Close();
	}
private:
	arg1_type	m_arg1;
  zwbind1<ret_type,arg1_type> _callbackfun;
};


template<class ret_type,class arg1_type,class arg2_type>
class ZwThread2:public ZwThread
{
public:
  ZwThread2(const char *Name,ret_type (*pfun)(arg1_type,arg2_type )):ZwThread(Name)
  {
    _callbackfun.bindfun(pfun);
  }
  template<class obj_type>
  ZwThread2(const char *Name,obj_type* pclass, ret_type (obj_type::*pmemfun)(arg1_type,arg2_type)):ZwThread(Name)
  {
    _callbackfun.bindfun(pclass,pmemfun);
  }
  ~ZwThread2()
  {
    Wait();
  }
  static DWORD  WINAPI  ZwThreadProc(LPVOID lpParam)
  {
    ZwThread2<ret_type,arg1_type,arg2_type> *pThis = (ZwThread2<ret_type,arg1_type,arg2_type>*)lpParam;
    pThis->_threadId = GetCurrentThreadId();
    SetThreadName(GetCurrentThreadId(), pThis->_name.c_str());
    pThis->CallUserFun();
    return 0;
  }
  void Run(arg1_type arg1,arg2_type arg2)
  {
    ZWASSERT(m_hThread == 0);
    _arg1 = arg1;
    _arg2 = arg2;
    m_hThread = ::CreateThread(NULL,0,ZwThreadProc,(void*)this,0,NULL);
    ZWASSERT(m_hThread != 0);
  }
  void CallUserFun()
  {
    _callbackfun.callfun(_arg1,_arg2);
    Close();
  }
private:
  arg1_type	_arg1;
  arg2_type	_arg2;
  zwbind2<ret_type,arg1_type,arg2_type> _callbackfun;
};