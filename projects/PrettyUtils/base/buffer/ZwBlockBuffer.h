#pragma once
#include "PrettyUtils\base\algorithm\ZwNolockCounter.h"
class ZwBlockBuffer
{
public:
  ZwBlockBuffer(unsigned int dwSize, unsigned int dwReserve = 0) : m_count(dwSize)
  {
    Init(dwSize, dwReserve);
  }
  ZwBlockBuffer() : m_count(1024 * 1024) { Init(1024 * 1024); }
  void Init(unsigned int dwSize, unsigned int dwReserve = 0)
  {
    m_count.Init(dwSize);
    m_dwReserve = dwReserve;
    m_wrapPending = false;
    m_pendingSkipLen = 0;
    if (m_pBuffer != NULL) {
      free(m_pBuffer);
      m_pBuffer = NULL;
    }
    m_pBuffer = (char *)malloc(dwSize);
  }
  ~ZwBlockBuffer()
  {
    if (m_pBuffer != NULL) {
      free(m_pBuffer);
    }
  }
  void Reset() { m_count.Reset(); m_wrapPending = false; m_pendingSkipLen = 0; }
  bool IsEmpty() { return m_count.GetSize() == 0; }

  unsigned int GetSize() { return m_count.GetSize(); }

  char *GetNoCopyBlockPtr(int nSize)
  {
    char *pRet = NULL;
    ZWASSERT(nSize >= 0);

    unsigned int nNeedSize = nSize + 4 + m_dwReserve;

    if (nNeedSize <= m_count.GetFree()) {
      unsigned int pos = m_count.GetWritePos();

      if (m_count.Capcity() - pos >= nNeedSize) {
        *(int *)(m_pBuffer + pos) = nSize;
        pRet                      = (char *)(m_pBuffer + pos + 4 + m_dwReserve);
      } else {
        unsigned skip_len = m_count.Capcity() - pos;

        if (skip_len + nNeedSize <= m_count.GetFree()) {
          if (skip_len >= 4) {
            *(int *)(m_pBuffer + pos) = 0;
          }
          // Defer m_count.Add(skip_len) — committed atomically in WriteNoCopyBlockPtr
          // to avoid TOCTOU where GetBlock sees the header at position 0 before
          // the caller has written the data.
          m_wrapPending = true;
          m_pendingSkipLen = skip_len;

          *(int *)(m_pBuffer) = nSize;
          pRet                = (char *)(m_pBuffer + 4 + m_dwReserve);
        }
      }
    }

    return pRet;
  }

  int WriteNoCopyBlockPtr(int nSize)
  {
    unsigned int toAdd = nSize + 4 + m_dwReserve;
    if (m_wrapPending) {
      toAdd += m_pendingSkipLen;
      m_wrapPending = false;
    }
    m_count.Add(toAdd);
    return 0;
  }

  int WriteBlock(const char *pchBuf, int nSize)
  {
    int bRet = 0;
    ZWASSERT(nSize >= 0);

    unsigned int nNeedSize = nSize + 4 + m_dwReserve;

    if (nNeedSize <= m_count.GetFree()) {
      unsigned int pos = m_count.GetWritePos();

      if (m_count.Capcity() - pos >= nNeedSize) {
        *(int *)(m_pBuffer + pos) = nSize;
        memcpy(m_pBuffer + pos + nNeedSize - nSize, pchBuf, nSize);
        bRet = 1;
      } else {
        int skip_len = m_count.Capcity() - pos;
        if (nNeedSize <= m_count.GetFree() - skip_len) {
          if (skip_len >= 4) {
            *(int *)(m_pBuffer + pos) = 0;
          }

          *(int *)(m_pBuffer) = nSize;
          memcpy(m_pBuffer + nNeedSize - nSize, pchBuf, nSize);
          nNeedSize += skip_len;
          bRet = 1;
        }
      }
      if (bRet) {
        m_count.Add(nNeedSize);
      }
    }
    if (!bRet) {
      //printf("--------------------------------buffer overflow\n");
    }
    return bRet;
  }

  int GetCapcity() { return m_count.Capcity() - 4; }

  int GetBlock(char **ppchBuf, int *len)
  {
    int bRet = 0;
    if (m_count.GetSize() > 0) {
      unsigned int pos = m_count.GetReadPos();
      int bReaded      = 0;
      if (pos <= m_count.Capcity() - 4) {
        *len = *(int *)(m_pBuffer + pos);
        if (*len > 0) {
          *ppchBuf = m_pBuffer + pos + 4 + m_dwReserve;
          bReaded  = 1;
          bRet     = 1;
        }
      }

      if (bReaded == 0) {
        m_count.Dec(m_count.Capcity() - pos);

        if (m_count.GetSize() > 0) {
          *len     = *(int *)(m_pBuffer);
          *ppchBuf = m_pBuffer + 4 + m_dwReserve;
          bRet     = 1;
        }
      }
    }
    return bRet;
  }
  void FreeBlock(int len) { m_count.Dec(len + 4 + m_dwReserve); }

private:
  ZwNolockCounter m_count;
  char *m_pBuffer = nullptr;
  unsigned int m_dwReserve = 0;
  bool m_wrapPending = false;
  unsigned int m_pendingSkipLen = 0;
};