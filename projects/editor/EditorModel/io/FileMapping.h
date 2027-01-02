#pragma  once
namespace editor_model {
class EDITOR_MODEL_EXPORT TempFile
{
public:
  TempFile();
  ~TempFile();

  bool Create();
  void Close();
  bool SetSize(size_t size);
  bool Valid() const;
  HANDLE Handle() const;
  std::wstring &GetPath() { return tmpMapPath_; }
protected:
  HANDLE file_ = nullptr;
  std::wstring tmpMapPath_;
};

class EDITOR_MODEL_EXPORT FileMapping {
 public:
  FileMapping();
  ~FileMapping();

  bool Create(size_t size, bool doMapOfView, const std::wstring &fileName = std::wstring());
  bool OpenMapFile(const std::wstring &mapPath,int fileSize);
  // Exchanges the two mappings; used to hand a freshly built mapping over to a
  // file object without copying the handles.
  void Swap(FileMapping &other);
  void Close();
  bool IsValid() const;
  bool IsViewValid() const;
  char *MapView() const;
  void *Memory() const;
  void  Unmap();
  void  UnmapEx(int flags);
  void *MapViewOfFile_3(void *mapAddr, int len, int flags);
  bool ReserveSpace(void *addr, int len);
  void *MapViewOfFile_4(void *mapAddr, int len);
  int GetFileSize() { return fileSize_; }
  void SetFileSize(int val) { fileSize_ = val; }
  std::wstring & GetFileMapName() { return mapName_; }
  HANDLE GetMapFile() { return mapping_; }
  int  GetViewSize() { return viewSize_; }
 protected:
  bool InitializeView(size_t size);
  HANDLE mapping_ = nullptr;
  void* view_ = nullptr;
  std::wstring mapName_;
  int fileSize_ = 0;
  int viewSize_  = 0;
};

class EDITOR_MODEL_EXPORT TempMapping
{
public:
  TempMapping();
  ~TempMapping();

  bool Initialize(size_t size);
  void *Memory() const;
  bool IsValid() const;
  void Close();
  int GetSize() { return fileSize_; }

protected:
  TempFile file_;
  FileMapping mapping_;
  int fileSize_ = 0;
};
}