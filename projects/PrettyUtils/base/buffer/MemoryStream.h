class PRETTYTEXT_CLASS MemoryStream
{
public:
  enum SeekOrigin { soBegin, soEnd, soCurrent };
  MemoryStream(void);
  virtual ~MemoryStream(void);

public:
  long Read(MemoryStream &dest, long bytes);
  long Read(void *dest, long bytes);
  bool Write(const MemoryStream &from, long bytes = -1);
  bool Write(const void *from, long bytes);
  long GetSize() const { return m_size; }
  long GetPos() const { return m_pos; }
  long GetCapacity() const { return m_capacity; }
  void *GetBuffer() const { return m_buffer; }
  void Seek(SeekOrigin so, long offset);
  void Clear();
  bool SaveToFile(const std::wstring &file);
  bool LoadFromFile(const std::wstring &file);
  bool Expand(long new_capacity = -1);
  void SetInitCapacity(long cc) { m_init_capacity = cc; }

private:
  MemoryStream(const MemoryStream &);
  MemoryStream &operator=(const MemoryStream &);

private:
  void *m_buffer;
  long m_size;
  long m_pos;
  long m_capacity;
  long m_init_capacity;
};