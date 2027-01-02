#pragma once

#include "ntdll_base.hpp"

#include <string>
#include <vector>

namespace filelocksmith::detail {

class NtdllExtensions : protected Ntdll
{
    constexpr static size_t DefaultResultBufferSize = 64 * 1024;
    constexpr static size_t MaxResultBufferSize = 1024 * 1024 * 1024;

    constexpr static int ObjectNameInformation = 1;
    constexpr static int SystemExtendedHandleInformation = 64;

    struct MemoryLoopResult
    {
        NTSTATUS status = 0;
        std::vector<BYTE> memory;
    };

    MemoryLoopResult NtQuerySystemInformationMemoryLoop(ULONG SystemInformationClass);

    std::wstring file_handle_to_kernel_name(HANDLE file_handle, std::vector<BYTE>& buffer);

public:
    struct ProcessInfo
    {
        DWORD pid = 0;
        std::wstring name;
        std::wstring user;
        std::vector<std::wstring> modules;
    };

    struct HandleInfo
    {
        ULONG_PTR pid = 0;
        ULONG_PTR handle = 0;
        std::wstring type_name;
        std::wstring kernel_file_name;
    };

    std::wstring file_handle_to_kernel_name(HANDLE file_handle);

    std::wstring path_to_kernel_name(LPCWSTR path);

    std::wstring pid_to_user(DWORD pid);

    std::vector<HandleInfo> handles() noexcept;

    // On failure, returns an empty vector.
    std::vector<ProcessInfo> processes() noexcept;
};

} // namespace filelocksmith::detail
