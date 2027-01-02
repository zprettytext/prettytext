#pragma once
enum ZwCommonStatus {
  ZwCommonStatus_InSearch           = 1 << 0,
  ZwCommonStatus_ExitThreadProc     = 1 << 1,
  ZwCommonStatus_FileContentSearch  = 1 << 2,
};
class PRETTYTEXT_CLASS ZwStatus
{
public:
	ZwStatus():m_nStatusCode(0)
	{
	}
	ZwStatus(UINT nCode)
	{
		m_nStatusCode = nCode;
	}
	BOOL  GetStatus(UINT status) const
	{
		return m_nStatusCode & status;
	}
    BOOL GetStatusYesOrNo(UINT yes, UINT no) const
    {
      return GetStatus(yes) || !GetStatus(no);
    }

    BOOL GetStatusYesAndNo(UINT yes, UINT no) const
    {
      return GetStatus(yes) && !GetStatus(no);
    }

	UINT  GetEntireStatus()
	{
		return m_nStatusCode ;
	}
    void  SetEntireStatus(UINT status)
    {
      m_nStatusCode = status;
    }
	void  SetStatus(UINT status,BOOL bSet)
	{
		if (bSet)
		{
			SetStatus(status);
		}
		else
		{
			UnSetStatus(status);
		}
	}
	void  SwitchStatus(UINT status)
	{
		if (GetStatus(status))
		{
			UnSetStatus(status);
		}
		else
		{
			SetStatus(status);
		}
	}
	void  SetStatus(UINT status)
	{
		UINT t =  status&m_nStatusCode;
		status  &= ~t;
		if (status > 0)
		{
			m_nStatusCode |= status;
		}
	}
	BOOL  GetMutiStatusAnd(UINT status)
	{
		return (m_nStatusCode & status) == status;
	}
	void UnSetStatus(UINT status)
	{
		UINT t =  status&(~m_nStatusCode);
		status  &= ~t;
		if (status > 0)
		{
			m_nStatusCode &= ~status;
		}
	}
	BOOL CompareStatus(UINT statusCode,UINT status)
	{
		return (m_nStatusCode & status) == (statusCode &  status);
	}
  void Reset(UINT statusCode = 0)
  {
    m_nStatusCode = statusCode;
  }
public:
	UINT m_nStatusCode;
};