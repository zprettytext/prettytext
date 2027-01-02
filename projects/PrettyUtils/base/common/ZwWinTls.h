#pragma  once
template <typename T>

class ZwWinTls
{
public:
  ZwWinTls()
  {
    _tls_index = TlsAlloc();
  }

  LPVOID GetValue()
  {
    return TlsGetValue(_tls_index);
  }

  void SetValue(LPVOID value)
  {
    TlsSetValue(_tls_index,value);
  }

  ~ZwWinTls()
  {
    TlsFree(_tls_index);
  }

private:
  DWORD  _tls_index;
  /*union {
    T      _tls_data;
    T      *_p_tls_data;
  };*/
};