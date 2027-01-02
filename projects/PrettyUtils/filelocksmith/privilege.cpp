#include "filelocksmith.hpp"

#include "unique_handle.hpp"

#pragma comment(lib, "Advapi32.lib")

namespace filelocksmith {

bool enable_debug_privilege() noexcept
{
    HANDLE raw_token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &raw_token))
    {
        return false;
    }
    detail::UniqueHandle token(raw_token);

    TOKEN_PRIVILEGES tp{};
    LUID luid{};
    if (!LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &luid))
    {
        return false;
    }

    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    if (!AdjustTokenPrivileges(token.get(), FALSE, &tp, sizeof(TOKEN_PRIVILEGES), nullptr, nullptr))
    {
        return false;
    }

    return GetLastError() != ERROR_NOT_ALL_ASSIGNED;
}

bool is_process_elevated() noexcept
{
    HANDLE raw_token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw_token))
    {
        return false;
    }
    detail::UniqueHandle token(raw_token);

    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    if (!GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &size))
    {
        return false;
    }

    return elevation.TokenIsElevated != 0;
}

bool terminate_process(std::uint32_t pid) noexcept
{
    detail::UniqueHandle process(OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid)));
    if (!process)
    {
        return false;
    }
    return TerminateProcess(process.get(), 0) != 0;
}

} // namespace filelocksmith
