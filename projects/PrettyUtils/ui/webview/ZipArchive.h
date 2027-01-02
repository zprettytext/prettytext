#pragma once
#include <minizip/unzip.h>
#include <minizip/ioapi.h>
#include <zconf.h>
#include <mutex>

class StreamReader
{
public:
  static std::shared_ptr<StreamReader> CreateForData(void* data, size_t size);

  virtual size_t Read(void* ptr, size_t size, size_t n) = 0;
  virtual int Seek(long offset, int whence) = 0;
  virtual size_t Tell() = 0;
  virtual int Eof() = 0;
  virtual ~StreamReader() {};
};

class CZipReader
{
public:
  CZipReader();
  ~CZipReader();
  bool Initialize(StreamReader* stream);
  bool MoveToFirstFile();
  bool MoveToNextFile();
  bool MoveToFile(const std::string& fileName, bool caseSensitive);
  bool Close();
  std::string GetFileName();
  INT64 GetFileSize();//Uncompressed size
  // Last write time of the current entry (0 when unknown): explorer columns need it.
  time_t GetFileModifiedTime();
  bool OpenFile(const std::string& password);
  bool CloseFile();
  int ReadFile(void* buffer, size_t bufferSize);
  long Tell();
  bool Eof();

  bool GetFileInfo();
  bool VerifyContext();

  bool GetFilePos(unz64_file_pos* filePos);
  bool GoToFilePos(unz64_file_pos* filePos);
  // General purpose bit flag of the current entry (bit 11 = UTF-8 file name).
  uLong GetNameFlag() const { return nameFlag_; }

protected:
  unzFile reader_;
  bool hasFileOpen_;
  bool hasFileInfo_;
  std::string fileName_;
  uLong nameFlag_ = 0;
  long fileSize_;
  time_t fileModified_;
};


class BytesReader : public StreamReader
{
public:
  BytesReader(void* data, long dataSize);
  ~BytesReader() override;

  virtual size_t Read(void* ptr, size_t size, size_t n);
  virtual int Seek(long offset, int whence);
  virtual size_t Tell();
  virtual int Eof();

  void SetData(void* data, long dataSize);

  void* GetData()
  {
    return data_;
  }

  size_t GetDataSize()
  {
    return offset_;
  }

protected:
  void* data_ = nullptr;
  long dataSize_ = 0;
  long offset_ = 0;
};

class CZipArchive
{
public:
  class CZipFile
  {
  public:
    CZipFile() = default;
    ~CZipFile() = default;

    bool Initialize(size_t dataSize)
    {
      data_ = std::shared_ptr<unsigned char>(new (std::nothrow)unsigned char[dataSize],
                                             std::default_delete<unsigned char[]>());
      if (nullptr != data_)
      {
        dataSize_ = dataSize;
        return true;
      }
      else
      {
        dataSize_ = 0;
        return false;
      }
    }
     
    void SetSize(size_t size)
    {
        dataSize_ = size;
    }

    void SetSource(std::shared_ptr<CZipReader> reader, std::shared_ptr<StreamReader> stream, const std::string& password,
                   std::shared_ptr<std::mutex> mutex)
    {
      m_reader = reader;
      m_stream = stream;
      m_password = password;
      m_mutex = mutex;
    }

    void SetFilePos(unz64_file_pos pos) 
    {
        filePos_ = pos;
    }

    bool EnsureLoaded() const
    {
       if (data_) return true;
       if (!m_reader) return false;
       // Logic to load data will be in GetData or explicitly called.
       // Since GetData is const and in header, we might need a friend or implementation in cpp.
       // But CZipFile functions are inline in header.
       // To avoid including logic in header, I'll move implementation to cpp or keep it simple here.
       // But CZipReader::GoToFilePos is not visible here? CZipReader is defined above.
       // Yes it is.
       
       // I'll define EnsureLoaded in cpp to avoid circular deps or complexity in header.
       return const_cast<CZipFile*>(this)->LoadData(); 
    }

    bool LoadData(); // Defined in cpp

    unz64_file_pos GetFilePos() const 
    {
        return filePos_;
    }

    bool IsLoaded() const 
    {
        return data_ != nullptr;
    }

    const std::shared_ptr<unsigned char> GetData() const
    {
      if (!data_) EnsureLoaded();
      return data_;
    }

    size_t GetDataSize() const
    {
      return dataSize_;
    }

    std::shared_ptr<StreamReader> GetStreamReader() const
    {
      if (!data_) EnsureLoaded();
      auto sr = StreamReader::CreateForData(data_.get(), dataSize_);
      return sr;
    }

    std::shared_ptr<unsigned char> data()
    {
      if (!data_) EnsureLoaded();
      return data_;
    }

  private:
    size_t dataSize_ = 0;
    std::shared_ptr<unsigned char> data_;
    unz64_file_pos filePos_ = {0};
    
    // Lazy loading source
    std::shared_ptr<CZipReader> m_reader;
    std::shared_ptr<StreamReader> m_stream;
    std::shared_ptr<std::mutex> m_mutex = std::make_shared<std::mutex>();
    std::string m_password;
  };

  using FileMap = std::map<std::string, std::shared_ptr<CZipFile>>;

  CZipArchive();
  ~CZipArchive();

  bool Load(std::shared_ptr<StreamReader>, const std::string& password, bool overwriteExisting);
  size_t GetFileCount();
  bool HasFile(const std::string& strFileName);
  std::shared_ptr<CZipFile> GetFile(const std::string& strFileName);
  bool RemoveFile(const std::string& strFileName);
  size_t GetFiles(FileMap& map) const;

protected:
  FileMap contents_;
  long sizeLoaded_ = 0;

  // Every CZipFile lazily reads through the same CZipReader/StreamReader, and the
  // favicon loader reads the archive from a worker thread while the UI thread
  // serves resources, so all archive access is serialised on this mutex.
  std::shared_ptr<std::mutex> m_mutex = std::make_shared<std::mutex>();
};
