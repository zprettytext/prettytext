#pragma once

// ---------------------------------------------------------------------------
// R2 SDK export macros
//
// The library is built as a 64-bit Windows DLL by default.
//   * R2_BUILD_DLL  -> defined while compiling the SDK itself (export)
//   * R2_SHARED     -> defined by consumers that link against the DLL (import)
// If neither is defined the symbols are resolved statically.
// ---------------------------------------------------------------------------

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(R2_BUILD_DLL)
#    define R2_API __declspec(dllexport)
#  elif defined(R2_SHARED)
#    define R2_API __declspec(dllimport)
#  else
#    define R2_API
#  endif
#  define R2_LOCAL
#else
#  if defined(R2_BUILD_DLL) && (defined(__GNUC__) || defined(__clang__))
#    define R2_API __attribute__((visibility("default")))
#  else
#    define R2_API
#  endif
#  define R2_LOCAL __attribute__((visibility("hidden")))
#endif

// MSVC: silence "std::string / std::vector member needs DLL interface" noise.
// The SDK is only supported with a matching toolset / runtime, which is the
// normal contract for a C++ DLL.
#if defined(_MSC_VER)
#  pragma warning(push)
#  pragma warning(disable : 4251 4275)
#endif

// <wingdi.h> (#define GetObject GetObjectA/W) clashes with R2Client::GetObject().
// Consumers that include <windows.h> before this header are covered here; when
// <windows.h> comes afterwards, `#undef GetObject` must be issued manually.
#if defined(GetObject)
#  undef GetObject
#endif
