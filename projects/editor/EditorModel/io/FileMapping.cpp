#include "stdafx.h"
#include "FileMapping.h"
#include <utility>

namespace editor_model
{

TempFile::TempFile(){}

TempFile::~TempFile()
{
  Close();
}

void TempFile::Close()
{
  if (Valid()) {
    CloseHandle(file_);
    file_ = nullptr;
    tmpMapPath_.clear();
  }
}

bool TempFile::Create()
{
  ZWASSERT(file_ == nullptr);
  tmpMapPath_ =  CreateTmpFileInDir(GetTempDir());
  if (tmpMapPath_.empty())
  {
    return false;
  }

  file_ =   CreateFile(tmpMapPath_.c_str(), GENERIC_READ|GENERIC_WRITE, FILE_SHARE_READ, nullptr,
    CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE, nullptr);

  if (file_ == INVALID_HANDLE_VALUE)
  {
    file_ = nullptr;
    return false;
  }
    
  return true;
}

bool TempFile::Valid() const
{
  return file_ != nullptr;
}

HANDLE TempFile::Handle() const
{
  return file_;
}

bool TempFile::SetSize(size_t size)
{
  return TruncateFile(file_, size);
}

FileMapping::FileMapping():mapping_(nullptr),view_(nullptr){}


FileMapping::~FileMapping()
{
  Close();
}

bool FileMapping::InitializeView(size_t size)
{
  ZWASSERT(view_ == nullptr);
  ZWASSERT(mapping_ != nullptr);

  view_ = ::MapViewOfFile(mapping_, FILE_MAP_WRITE, 0, 0, size);
  if (!view_) {
    Close();
    return false;
  }
  viewSize_ = size;
  return true;
}

void *FileMapping::Memory() const
{
  auto *mem = reinterpret_cast<uint8_t *>(view_);
  ZWASSERT(mem);
  return mem;
}

bool FileMapping::Create(size_t size,bool doMapOfView,const std::wstring &fileName)
{
  ZWASSERT(!IsValid());
  fileSize_ = size;
  mapName_  = fileName;
  if (mapName_.empty())
  {
    mapName_  = GetGuid();
  }
  
  mapping_ = ::CreateFileMapping(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, size,  mapName_.c_str());
  if (!mapping_)
    return false;

  if (doMapOfView)
  {
    return InitializeView(size);
  }
  
  return true;
}

void FileMapping::Swap(FileMapping &other)
{
  std::swap(mapping_, other.mapping_);
  std::swap(view_, other.view_);
  mapName_.swap(other.mapName_);
  std::swap(fileSize_, other.fileSize_);
  std::swap(viewSize_, other.viewSize_);
}

bool FileMapping::OpenMapFile(const std::wstring &mapPath, int fileSize)
{
  ZWASSERT(!IsValid());
  
  mapping_  = ::OpenFileMappingW(FILE_MAP_READ, FALSE, mapPath.c_str());
  if (!mapping_)
    return false;

  view_  = ::MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0);
  fileSize_ = fileSize;

  return  true;
}

void FileMapping::Unmap() 
{
  if (view_)
    ::UnmapViewOfFile(view_);
  view_ = nullptr;
  viewSize_ = 0;
}

void FileMapping::UnmapEx(int flags)
{
  if (view_)
    ::UnmapViewOfFileEx(view_,flags);
  view_     = nullptr;
  viewSize_ = 0;
}

void* FileMapping::MapViewOfFile_3(void* mapAddr, int len, int flags)
{
  len       = 4096 * ((len + 4095) / 4096);
  void * ret =  ::MapViewOfFile3(mapping_, nullptr, mapAddr, 0, len, flags, PAGE_READWRITE, nullptr, 0);

  if (ret)
  {
    view_     = ret;
    viewSize_ = len;
  }

  return ret;
}

bool FileMapping::ReserveSpace(void *addr, int len)
{
  void *p = VirtualAlloc2(nullptr, addr, len, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0);
  return p != nullptr;
}


void *FileMapping::MapViewOfFile_4(void *mapAddr, int len)
{
  len = 4096 * ((len + 4095) / 4096);
  void *ret =
    ::MapViewOfFile3(mapping_, nullptr, mapAddr, 0, len, 0, PAGE_READWRITE, nullptr, 0);

  if (ret) {
    view_     = ret;
    viewSize_ = len;
  }

  return ret;
}

void FileMapping::Close()
{
  if (view_)
    ::UnmapViewOfFile(view_);
  if (mapping_)
    ::CloseHandle(mapping_);
  mapping_ = nullptr;
  view_    = nullptr;
  mapName_.clear();
  fileSize_ = 0;
  viewSize_ = 0;
}

bool FileMapping::IsValid() const
{
  return mapping_ != nullptr;
}    

bool FileMapping::IsViewValid() const
{
  return view_ != nullptr;
} 

char *FileMapping::MapView() const
{
  return (char*)view_;
}


/////////////////////////////////////////////////////////////////////////////////////////////////////////////////


TempMapping::TempMapping() {}
TempMapping::~TempMapping() {}

bool TempMapping::Initialize(size_t size)
{
  if (!file_.Create() || !file_.SetSize(size) || !mapping_.Create(size,true)) {
    file_.Close();
    return false;
  }
  fileSize_ = size;
  return true;
}

void *TempMapping::Memory() const
{
  auto *mem = reinterpret_cast<uint8_t *>(mapping_.MapView());
  ZWASSERT(mem);
  return mem;
}

bool TempMapping::IsValid() const
{
  return mapping_.IsValid();
}

void TempMapping::Close() 
{
  mapping_.Close();
  file_.Close();
  fileSize_ = 0;
}
} // namespace editor_model
