#include "stdafx.h"
#include "MemoryStream.h"

namespace {
bool FileExists1(const std::wstring &fn)
{
  WIN32_FIND_DATAW fd;
  HANDLE hFile = FindFirstFileW(fn.c_str(), &fd);
  return (hFile != INVALID_HANDLE_VALUE);
}
bool LoadFileToBuffer(const std::wstring &file, /*outer*/ void **buf, /*outer*/ DWORD &bufsize)
{
  bool bSuccess = false;
  if (!FileExists1(file))
    return false;
  HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
    FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      DWORD iSize = GetFileSize(h, NULL);
      if (iSize == INVALID_FILE_SIZE)
        break;
      SetFilePointer(h, 0, NULL, FILE_BEGIN);
      *buf = malloc(iSize);
      if (NULL == *buf)
        break;
      DWORD iReaded = 0;
      if (ReadFile(h, *buf, iSize, &iReaded, NULL)) {
        bufsize  = iSize;
        bSuccess = true;
      }
    } while (0);
    CloseHandle(h);
  }
  return bSuccess;
}

bool SaveBufferToFile(const std::wstring &file, const void *buf, DWORD bufsize)
{
  if (NULL == buf || bufsize == 0)
    return false;
  bool bSuccess = false;
  HANDLE h      = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
         FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      SetFilePointer(h, 0, NULL, FILE_BEGIN);
      DWORD wted = 0;
      if (TRUE == WriteFile(h, buf, bufsize, &wted, NULL)) {
        bSuccess = true;
      }
    } while (0);
    CloseHandle(h);
  }
  return bSuccess;
}
inline void IncPtr(void** p, int i) { *p = (void*)((DWORD_PTR)*p + i); }
}


MemoryStream::MemoryStream() : m_buffer(NULL), m_size(0), m_pos(0), m_capacity(0), m_init_capacity(1024) {}

MemoryStream::~MemoryStream()
{
  Clear();
}

long MemoryStream::Read(MemoryStream &dest, long bytes)
{
  long new_bytes = std::min(m_size - m_pos, bytes);
  if (new_bytes <= 0)
    return 0;
  void *p = m_buffer;
  IncPtr(&p, m_pos);
  dest.Write(p, new_bytes);
  m_pos += new_bytes;
  return new_bytes;
}

long MemoryStream::Read(void *dest, long bytes)
{
  if (bytes <= 0)
    return 0;
  long ret = std::min(bytes, m_size - m_pos);
  if (ret <= 0)
    return 0;
  void *p = m_buffer;
  IncPtr(&p, m_pos);
  memcpy(dest, p, ret);
  m_pos += ret;
  return ret;
}

bool MemoryStream::Write(const MemoryStream &from, long bytes /*= -1*/)
{
  if (bytes < -1 || bytes == 0 || bytes > from.GetSize())
    return false;
  long lsize = 0;
  if (-1 == bytes)
    lsize = from.GetSize();
  else
    lsize = bytes;
  long add_size = lsize - (m_capacity - m_pos);
  while (add_size > 0) {
    if (!Expand())
      return false;
    add_size = lsize - (m_capacity - m_pos);
  }
  void *p = m_buffer;
  IncPtr(&p, m_pos);
  memcpy(p, from.GetBuffer(), lsize);
  m_pos += lsize;
  m_size = std::max(m_size, m_pos);
  return true;
}

bool MemoryStream::Write(const void *from, long bytes)
{
  if (bytes <= 0)
    return false;
  long add_size = bytes - (m_capacity - m_pos);
  while (add_size > 0) {
    if (!Expand())
      return false;
    add_size = bytes - (m_capacity - m_pos);
  }
  void *p = m_buffer;
  IncPtr(&p, m_pos);
  memcpy(p, from, bytes);
  m_pos += bytes;
  m_size = std::max(m_size, m_pos);
  return true;
}

void MemoryStream::Seek(SeekOrigin so, long offset)
{
  if (m_size <= 0)
    return;
  long os = 0;
  if (so == soBegin)
    os = offset;
  else if (so == soEnd)
    os = m_size - 1 + offset;
  else if (so == soCurrent)
    os = m_pos + offset;
  else
    return;
  if (os < 0)
    os = 0;
  else if (os >= m_size)
    os = m_size - 1;
  m_pos = os;
}

void MemoryStream::Clear()
{
  free(m_buffer);
  m_buffer   = NULL;
  m_pos      = 0;
  m_size     = 0;
  m_capacity = 0;
}

bool MemoryStream::LoadFromFile(const std::wstring &file)
{
  void *buf     = NULL;
  DWORD bufsize = 0;
  if (LoadFileToBuffer(file, &buf, bufsize)) {
    Clear();
    Write(buf, bufsize);
    free(buf);
    return true;
  }
  return false;
}

bool MemoryStream::SaveToFile(const std::wstring &file)
{
  return SaveBufferToFile(file, m_buffer, m_size);
}

bool MemoryStream::Expand(long new_capacity /*= -1*/)
{
  long newp = m_capacity * 2;
  if (0 == newp)
    newp = m_init_capacity;
  if (new_capacity != -1)
    newp = new_capacity;
  if (newp <= m_capacity)
    return false;
  void *new_buf = NULL;
  if (m_buffer == NULL)
    new_buf = malloc(newp);
  else
    new_buf = realloc(m_buffer, newp);
  if (NULL == new_buf)
    return false;
  m_buffer   = new_buf;
  m_capacity = newp;
  return true;
}