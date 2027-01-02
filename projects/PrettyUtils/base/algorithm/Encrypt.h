#pragma once
#include <wincrypt.h>


class PRETTYTEXT_CLASS Encrypt
{
public:
  Encrypt();
  bool CreateCryptSession();
  void DestroyCryptSession();
  bool EncryptData(std::string& in);
  bool DecryptData(std::string& in);
  bool StringToByteArray(const std::string& str, BYTE* byteArray, DWORD& byteArraySize);
  std::string  StringToHex(const std::string& input);
  std::string  HexToString(const std::string& hexString);
  ~Encrypt();
  static Encrypt& GetInstance();
  
private:
  std::string m_encryptKey;
  NCRYPT_PROV_HANDLE hProvider_ = 0;
  NCRYPT_KEY_HANDLE  hKey_ = 0;
};