#include "stdafx.h"
#include "Encrypt.h"
#include <sstream>
#include <comdef.h>
#include <ncrypt.h>
#include <Wbemidl.h>
#pragma comment(lib, "ncrypt.lib")
#define  DEVHLPER_ENCRPTKEY_NAME _T("prettytext.text.aes256key")

static const BYTE aesIV[] =
{
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F
};


Encrypt::~Encrypt()
{
  DestroyCryptSession();
}

Encrypt& Encrypt::GetInstance()
{
  static Encrypt s_instance;
  return s_instance;
}

Encrypt::Encrypt()
{
  CreateCryptSession();
}

bool Encrypt::CreateCryptSession()
{
  SECURITY_STATUS status = NCryptOpenStorageProvider(&hProvider_, MS_KEY_STORAGE_PROVIDER, 0);
  if (status != ERROR_SUCCESS) {
    return false;
  }

  status = NCryptOpenKey(hProvider_, &hKey_, DEVHLPER_ENCRPTKEY_NAME, 0, 0);
  if (status == NTE_BAD_KEYSET)
  {
    status = NCryptCreatePersistedKey(hProvider_, &hKey_, BCRYPT_AES_ALGORITHM, DEVHLPER_ENCRPTKEY_NAME, AT_KEYEXCHANGE, NCRYPT_OVERWRITE_KEY_FLAG);
    if (status != ERROR_SUCCESS) {
      return false;
    }

    DWORD keyLength = 256;
    status = NCryptSetProperty(hKey_, NCRYPT_LENGTH_PROPERTY, (PBYTE)&keyLength, sizeof(DWORD), 0);
    if (status != ERROR_SUCCESS) {
      return false;
    }

    status = NCryptFinalizeKey(hKey_, 0);
    if (status != ERROR_SUCCESS) {
      return false;
    }
  }
  LPCWSTR chainMode = BCRYPT_CHAIN_MODE_CFB;
  status = NCryptSetProperty(hKey_, NCRYPT_CHAINING_MODE_PROPERTY, (PBYTE)chainMode, wcslen(chainMode) * 2 + 2, 0);
  if (status != ERROR_SUCCESS) {
    return false;
  }

  return true;
}

void Encrypt::DestroyCryptSession()
{
  if (hKey_)
  {
    NCryptFreeObject(hKey_);
    hKey_ = NULL;
  }
  if (hProvider_)
  {
    NCryptFreeObject(hProvider_);
    hProvider_ = NULL;
  }
}

bool Encrypt::EncryptData(std::string& in)
{
  if (hKey_ == NULL || in.size() == 0)
  {
    return false;
  }

  if (ERROR_SUCCESS != NCryptSetProperty(hKey_, BCRYPT_INITIALIZATION_VECTOR, (PBYTE)aesIV, sizeof(aesIV), 0)) {
    return false;
  }
 
  DWORD len = in.size();
  if (ERROR_SUCCESS == NCryptEncrypt(hKey_, (PBYTE)in.data(), (DWORD)in.size(), NULL, (BYTE*)&in[0], len, &len, 0)) {
    in = StringToHex(in);
    return true;
  }

  return false;
}

bool Encrypt::DecryptData(std::string& in)
{
  if (hKey_ == NULL)
  {
    return FALSE;
  }

  if (ERROR_SUCCESS != NCryptSetProperty(hKey_, BCRYPT_INITIALIZATION_VECTOR, (PBYTE)aesIV, sizeof(aesIV), 0)) {
    return false;
  }

  in = HexToString(in);

  DWORD len = in.size();
  if (ERROR_SUCCESS == NCryptDecrypt( hKey_, (PBYTE)in.data(), (DWORD)in.size(), NULL, (BYTE*)&in[0], len, &len, 0))
  {
    return true;
  }

  return false;
}

bool Encrypt::StringToByteArray(const std::string& str, BYTE* byteArray, DWORD& byteArraySize)
{
  if (byteArray == nullptr) {
    return false;
  }

  if (byteArraySize < str.length()) {
    byteArraySize = str.length();
    return false;
  }

  for (size_t i = 0; i < str.length(); i++) {
    byteArray[i] = static_cast<BYTE>(str[i]);
  }

  byteArraySize = static_cast<DWORD>(str.length());
  return true;
}

std::string Encrypt::StringToHex(const std::string& input)
{
  std::stringstream ss;
  ss << std::hex << std::uppercase;

  for (char ch : input)
  {
    ss.width(2);
    ss.fill('0');
    ss << static_cast<int>(static_cast<unsigned char>(ch));
  }

  return ss.str();
}

std::string Encrypt::HexToString(const std::string& hexString)
{
  std::string result;
  if (hexString.empty() || 0 != (hexString.length() % 2))
  {
    return result;
  }

  for (size_t i = 0; i < hexString.length(); i += 2) {
    std::string byteString = hexString.substr(i, 2);
    char byte = static_cast<char>(std::stoi(byteString, nullptr, 16));
    result.push_back(byte);
  }

  return result;
}
