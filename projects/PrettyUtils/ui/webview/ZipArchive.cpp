#include "stdafx.h"
#include "ZipArchive.h"


std::shared_ptr<StreamReader> StreamReader::CreateForData(void* data, size_t size)
{
  std::shared_ptr<StreamReader>  reader;
  if (nullptr != data && size > 0)
  {
    reader = std::make_shared<BytesReader>(data, size);
  }
  return reader;
}

BytesReader::BytesReader(void* data, long dataSize)
{
   SetData(data, dataSize);
}

BytesReader::~BytesReader()
{
  if (data_)
  {
    free(data_);
    data_ = nullptr;
  }
  
  offset_ = 0;
  dataSize_ = 0;
}

size_t BytesReader::Read(void* ptr, size_t size, size_t n)
{
  size_t s = (dataSize_ - offset_) / size;
  size_t ret = (n < s ? n : s);
  memcpy_s(ptr, ret * size, (reinterpret_cast<char*>(data_)) + offset_, ret * size);
  offset_ += ret * size;
  return ret;
}

int BytesReader::Seek(long offset, int whence)
{
  int rv = -1L;

  switch (whence)
  {
  case SEEK_CUR:
    {
      if (offset_ + offset > dataSize_ || offset_ + offset < 0)
      {
        break;
      }
      offset_ += offset;
      rv = 0;
    }
    break;
  case SEEK_END:
    {
      const auto offset_abs = std::abs(offset);
      if (offset_abs > dataSize_)
      {
        break;
      }
      offset_ = dataSize_ - offset_abs;
      rv = 0;
    }
    break;
  case SEEK_SET:
    {
      if (offset > dataSize_ || offset < 0)
      {
        break;
      }
      offset_ = offset;
      rv = 0;
    }
    break;
  default: break;
  }

  return rv;
}

size_t BytesReader::Tell()
{
  return offset_;
}

int BytesReader::Eof()
{
  return (offset_ >= dataSize_);
}

void BytesReader::SetData(void* data, long dataSize)
{
  if(nullptr == data || dataSize <= 0)//illegal data refused now
  {
    return;
  }

  offset_ = 0;
  dataSize_ = dataSize;
  if (data_)
  {
    free(data_);
    data_ = nullptr;
  }

  data_ = malloc(dataSize);
  if (nullptr != data_)
  {
    memcpy_s(data_, dataSize, data, dataSize);
  }
}

CZipReader::CZipReader() :
  reader_(nullptr),
  hasFileOpen_(false),
  hasFileInfo_(false),
  fileSize_(0),
  fileModified_(0)
{
}

CZipReader::~CZipReader()
{
  if (reader_ != nullptr)
  {
    if (!VerifyContext())
    {
      if (hasFileOpen_)
      {
        unzCloseCurrentFile(reader_);
      }
      unzClose(reader_);
    }
    else
    {
      Close();
    }
  }
}


voidpf ZCALLBACK zlib_open_callback OF((voidpf opaque,const void*filename,int mode))
{
  // The stream is already implicitly open so just return the pointer.
  return opaque;
}

uLong ZCALLBACK zlib_read_callback OF((voidpf opaque,voidpf stream,void *buf, uLong size))
{
  auto reader = static_cast<StreamReader*>(opaque);
  if (nullptr != reader)
  {
    return reader->Read(buf, 1, size);
  }

    return 0;
}

ZPOS64_T ZCALLBACK zlib_tell_callback OF((voidpf opaque, voidpf stream))
{
  auto reader = static_cast<StreamReader*>(opaque);
  if (nullptr != reader)
  {
    return reader->Tell();
  }

  return 0;
}

long ZCALLBACK zlib_seek_callback OF((voidpf opaque , voidpf stream, ZPOS64_T offset, int origin))
{
  const auto reader = static_cast<StreamReader*>(opaque);
  if (nullptr == reader)
  {
    return 0;
  }

  int whence;
  switch (origin)
  {
  case ZLIB_FILEFUNC_SEEK_CUR:
    whence = SEEK_CUR;
    break;
  case ZLIB_FILEFUNC_SEEK_END:
    whence = SEEK_END;
    break;
  case ZLIB_FILEFUNC_SEEK_SET:
    whence = SEEK_SET;
    break;
  default:
    return -1;
  }
  return reader->Seek((long)offset, whence);
}

int ZCALLBACK zlib_close_callback OF((voidpf opaque, voidpf stream))
{
  //delete reader;//where it alloc ,where it delete
  return 0;
}

int ZCALLBACK zlib_error_callback OF((voidpf opaque, voidpf stream))
{
  return 0;
}

bool CZipReader::Initialize(StreamReader* stream)
{
  zlib_filefunc64_def filefunc_def;
  filefunc_def.zopen64_file = zlib_open_callback;
  filefunc_def.zread_file = zlib_read_callback;
  filefunc_def.zwrite_file = nullptr;
  filefunc_def.ztell64_file = zlib_tell_callback;
  filefunc_def.zseek64_file = zlib_seek_callback;
  filefunc_def.zclose_file = zlib_close_callback;
  filefunc_def.zerror_file = zlib_error_callback;
  filefunc_def.opaque = static_cast<voidpf>(stream);


  reader_ = unzOpen2_64("", &filefunc_def);
  return (reader_ != nullptr);
}



bool CZipReader::GetFilePos(unz64_file_pos* filePos)
{
  if (!VerifyContext())
  {
    return false;
  }
  return unzGetFilePos64(reader_, filePos) == UNZ_OK;
}

bool CZipReader::GoToFilePos(unz64_file_pos* filePos)
{
  if (!VerifyContext())
  {
    return false;
  }
  if (hasFileOpen_)
  {
      CloseFile();
  }
  hasFileInfo_ = false; // Invalidate cache
  return unzGoToFilePos64(reader_, filePos) == UNZ_OK;
}

bool CZipReader::VerifyContext()
{
  return (reader_ != nullptr);
}

bool CZipReader::MoveToFirstFile()
{
  if (!VerifyContext())
  {
    return false;
  }

  if (hasFileOpen_)
  {
    CloseFile();
  }

  hasFileInfo_ = false;

  return (unzGoToFirstFile(reader_) == UNZ_OK);
}

bool CZipReader::OpenFile(const std::string& password)
{
  if (!VerifyContext())
  {
    return false;
  }

  if (hasFileOpen_)
  {
    CloseFile();
  }

  bool ret;

  if (password.empty())
  {
    ret = (unzOpenCurrentFile(reader_) == UNZ_OK);
  }
  else
  {
    ret = (unzOpenCurrentFilePassword(reader_, password.c_str()) == UNZ_OK);
  }

  if (ret)
  {
    hasFileOpen_ = true;
  }
  return ret;
}

bool CZipReader::CloseFile()
{
  if (!VerifyContext() || !hasFileOpen_)
  {
    return false;
  }

  hasFileOpen_ = false;
  hasFileInfo_ = false;

  return (unzCloseCurrentFile(reader_) == UNZ_OK);
}

bool CZipReader::MoveToNextFile()
{
  if (!VerifyContext())
  {
    return false;
  }

  if (hasFileOpen_)
  {
    CloseFile();
  }

  hasFileInfo_ = false;

  return (unzGoToNextFile(reader_) == UNZ_OK);
}

bool CZipReader::MoveToFile(const std::string& fileName, bool caseSensitive)
{
  if (!VerifyContext())
  {
    return false;
  }

  if (hasFileOpen_)
  {
    CloseFile();
  }

  hasFileInfo_ = false;
  return (unzLocateFile(reader_, fileName.c_str(),
                        (caseSensitive ? 1 : 2)) == UNZ_OK);
}

INT64 CZipReader::GetFileSize()
{
  if (!VerifyContext() || !GetFileInfo())
  {
    return -1;
  }

  return fileSize_;
}

time_t CZipReader::GetFileModifiedTime()
{
  if (!VerifyContext() || !GetFileInfo())
  {
    return 0;
  }

  return fileModified_;
}

bool CZipReader::Close()
{
  if (!VerifyContext())
  {
    return false;
  }

  if (hasFileOpen_)
  {
    CloseFile();
  }

  int result = unzClose(reader_);
  reader_ = nullptr;
  return (result == UNZ_OK);
}

std::string CZipReader::GetFileName()
{
  if (!VerifyContext() || !GetFileInfo())
  {
    return "";
  }

  return fileName_;
}

bool CZipReader::GetFileInfo()
{
  if (hasFileInfo_)
  {
    return true;
  }

  char file_name[512] = {0};
  unz_file_info file_info;
  memset(&file_info, 0, sizeof(file_info));

  if (unzGetCurrentFileInfo(reader_, &file_info, file_name, sizeof(file_name),
                            NULL, 0, NULL, 0) != UNZ_OK)
  {
    return false;
  }

  hasFileInfo_ = true;
  fileName_ = file_name;
  nameFlag_ = file_info.flag;
  fileSize_ = file_info.uncompressed_size;

  struct tm time{};
  memset(&time, 0, sizeof(time));
  time.tm_sec = file_info.tmu_date.tm_sec;
  time.tm_min = file_info.tmu_date.tm_min;
  time.tm_hour = file_info.tmu_date.tm_hour;
  time.tm_mday = file_info.tmu_date.tm_mday;
  time.tm_mon = file_info.tmu_date.tm_mon;
  time.tm_year = file_info.tmu_date.tm_year - 1900; // Years since 1900.
  fileModified_ = mktime(&time);

  return true;
}

int CZipReader::ReadFile(void* buffer, size_t bufferSize)
{
  if (!VerifyContext() || !hasFileOpen_)
  {
    return -1;
  }
  if (nullptr != buffer)
  {
    return unzReadCurrentFile(reader_, buffer, bufferSize);
  }

  return 0;
}

long CZipReader::Tell()
{
  if (!VerifyContext() || !hasFileOpen_)
  {
    return -1;
  }

  return (long)unztell64(reader_);
}


bool CZipReader::Eof()
{
  if (!VerifyContext() || !hasFileOpen_)
  {
    return true;
  }

  return (unzeof(reader_) == 1 ? true : false);
}

bool CZipArchive::CZipFile::LoadData()
{
  std::lock_guard<std::mutex> lock(*m_mutex);
  if (data_)
  {
    return true;
  }
  
  if (!m_reader || !m_stream)
  {
    return false;
  }

  // Save current state of reader? No, reader is shared but we should assume single threaded access for now.
  // We just jump to our file.
  
  if (!m_reader->GoToFilePos(&filePos_))
  {
    return false;
  }

  if (!m_reader->OpenFile(m_password))
  {
    return false;
  }

  if (dataSize_ > 0)
  {
    if (!Initialize(dataSize_))
    {
      m_reader->CloseFile();
      return false;
    }

    auto* pData = data_.get();
    size_t offset = 0;
    while (offset < dataSize_)
    {
        int read = m_reader->ReadFile(pData + offset, dataSize_ - offset);
        if (read <= 0)
        {
            break;
        }
        offset += read;
    }
  }

  m_reader->CloseFile();

  // Release references to save resources or keep them?
  // If we release them, we can't reload. But once loaded, data_ is present.
  // We can release.
  m_reader.reset();
  m_stream.reset();
  m_password.clear();

  return true;
}

CZipArchive::CZipArchive()
= default;

CZipArchive::~CZipArchive()
= default;

size_t CZipArchive::GetFileCount()
{
  std::lock_guard<std::mutex> lock(*m_mutex);
  return contents_.size();
}

bool CZipArchive::HasFile(const std::string& strFileName)
{
  std::lock_guard<std::mutex> lock(*m_mutex);
  FileMap::const_iterator it = contents_.find(strFileName);
  return (it != contents_.end());
}


std::shared_ptr<CZipArchive::CZipFile> CZipArchive::GetFile(const std::string& strFileName)
{
  std::lock_guard<std::mutex> lock(*m_mutex);
  FileMap::const_iterator it = contents_.find(strFileName);
  if (it != contents_.end())
  {
    return it->second;
  }
  return nullptr;
}

bool CZipArchive::RemoveFile(const std::string& strFileName)
{
  std::lock_guard<std::mutex> lock(*m_mutex);
  auto it = contents_.find(strFileName);
  if (it != contents_.end())
  {
    contents_.erase(it);
    return true;
  }
  return false;
}

size_t CZipArchive::GetFiles(FileMap& map) const
{
  std::lock_guard<std::mutex> lock(*m_mutex);
  map = contents_;
  return contents_.size();
}

bool CZipArchive::Load(std::shared_ptr<StreamReader> stream, const std::string& password, bool overwriteExisting)
{
  std::lock_guard<std::mutex> lock(*m_mutex);
  if (nullptr == stream)
  {
    return false;
  }
  
  const std::shared_ptr<CZipReader> reader = std::make_shared<CZipReader>();
  if (nullptr == reader)
  {
    return false;
  }

  if (!reader->Initialize(stream.get()))//delete reader may delete the steam,stop it from deleting
  {
    return false;
  }

  if (!reader->MoveToFirstFile())
  {
    return false;
  }

  long sizeAccumulation = sizeLoaded_;
  FileMap additionalContents;

  do
  {
    const long size = static_cast<long>(reader->GetFileSize());
    if (0 == size )
    {
      // Directory or empty file
      continue;
    }
    
    // Skip opening file here for performance (Lazy Load)
    // if (!reader->OpenFile(password)) ...

    std::string strFileName = reader->GetFileName();
    std::replace(strFileName.begin(), strFileName.end(), '\\', '/');

    auto it = contents_.find(strFileName);
    if (it != contents_.end())
    {
      if (!overwriteExisting)
      {
        continue;
      }
      if(nullptr != it->second)
      {
        sizeAccumulation -= it->second->GetDataSize();
      }
    }

    sizeAccumulation += size;
   

    std::shared_ptr<CZipFile> zipFile = std::make_shared<CZipFile>();
    if (nullptr == zipFile)
    {
      continue;
    }

    // Set size without allocating memory
    zipFile->SetSize(size);
    
    // Store position and source for lazy loading
    unz64_file_pos pos;
    if (reader->GetFilePos(&pos))
    {
        zipFile->SetFilePos(pos);
        zipFile->SetSource(reader, stream, password, m_mutex); // Pass reader/stream for deferred loading
    }
    else
    {
        continue;
    }

    // NO data reading here!

    additionalContents.insert(std::make_pair(strFileName, zipFile));
  }
  while (reader->MoveToNextFile());

  //flush new data
  for(auto iter : additionalContents)
  {
    if(overwriteExisting)
    {
      contents_.insert_or_assign(iter.first,iter.second);
    }
    else
    {
      contents_.insert(iter);
    }
  }
  sizeLoaded_ = sizeAccumulation;

  return true;
}
