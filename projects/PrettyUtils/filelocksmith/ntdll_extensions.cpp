#include "ntdll_extensions.hpp"
#include "unique_handle.hpp"

#include <Psapi.h>

#include <atomic>
#include <map>
#include <thread>

#pragma comment(lib, "Psapi.lib")

#ifndef STATUS_INFO_LENGTH_MISMATCH
#define STATUS_INFO_LENGTH_MISMATCH ((LONG)0xC0000004)
#endif

namespace filelocksmith::detail {
namespace {

std::wstring unicode_to_str(UNICODE_STRING unicode_str)
{
    if (unicode_str.Buffer == nullptr || unicode_str.Length == 0)
    {
        return {};
    }
    return std::wstring(unicode_str.Buffer, unicode_str.Length / sizeof(WCHAR));
}

std::wstring get_module_name(HANDLE process, HMODULE mod)
{
    wchar_t buffer[MAX_PATH + 1];
    DWORD actual_length = GetModuleFileNameExW(process, mod, buffer, MAX_PATH + 1);
    if (actual_length == 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER)
    {
        const DWORD long_path_length = 0xFFFF;
        std::wstring long_filename(long_path_length, L'\0');
        actual_length = GetModuleFileNameExW(process, mod, long_filename.data(), long_path_length);
        if (actual_length == 0)
        {
            return {};
        }
        long_filename.resize(actual_length);
        return long_filename;
    }

    return { buffer, actual_length };
}

constexpr size_t DefaultModulesResultSize = 512;

std::vector<std::wstring> process_modules(DWORD pid)
{
    UniqueHandle process(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid));
    if (!process)
    {
        return {};
    }

    std::vector<std::wstring> result;
    std::vector<HMODULE> modules(DefaultModulesResultSize);

    while (true)
    {
        DWORD needed = 0;
        if (!EnumProcessModules(
                process.get(),
                modules.data(),
                static_cast<DWORD>(modules.size() * sizeof(HMODULE)),
                &needed))
        {
            return {};
        }

        if (needed > modules.size() * sizeof(HMODULE))
        {
            modules.resize(needed / sizeof(HMODULE));
            continue;
        }

        modules.resize(needed / sizeof(HMODULE));
        for (auto mod : modules)
        {
            result.push_back(get_module_name(process.get(), mod));
        }
        break;
    }

    return result;
}

} // namespace

NtdllExtensions::MemoryLoopResult NtdllExtensions::NtQuerySystemInformationMemoryLoop(
    ULONG SystemInformationClass)
{
    MemoryLoopResult result;
    result.memory.resize(DefaultResultBufferSize);

    while (result.memory.size() <= MaxResultBufferSize)
    {
        ULONG result_len = 0;
        result.status = NtQuerySystemInformation(
            SystemInformationClass,
            result.memory.data(),
            static_cast<ULONG>(result.memory.size()),
            &result_len);

        if (result.status == STATUS_INFO_LENGTH_MISMATCH)
        {
            result.memory.resize(result.memory.size() * 2);
            continue;
        }

        if (NT_ERROR(result.status))
        {
            result.memory.clear();
        }

        return result;
    }

    result.status = STATUS_INFO_LENGTH_MISMATCH;
    result.memory.clear();
    return result;
}

std::wstring NtdllExtensions::file_handle_to_kernel_name(HANDLE file_handle, std::vector<BYTE>& buffer)
{
    if (GetFileType(file_handle) != FILE_TYPE_DISK)
    {
        return L"";
    }

    ULONG return_length = 0;
    auto status = NtQueryObject(
        file_handle,
        ObjectNameInformation,
        buffer.data(),
        static_cast<ULONG>(buffer.size()),
        &return_length);
    if (NT_SUCCESS(status))
    {
        auto object_name_info = reinterpret_cast<UNICODE_STRING*>(buffer.data());
        return unicode_to_str(*object_name_info);
    }

    return L"";
}

std::wstring NtdllExtensions::file_handle_to_kernel_name(HANDLE file_handle)
{
    std::vector<BYTE> buffer(DefaultResultBufferSize);
    return file_handle_to_kernel_name(file_handle, buffer);
}

std::wstring NtdllExtensions::path_to_kernel_name(LPCWSTR path)
{
    UniqueHandle file_handle(CreateFileW(
        path,
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        nullptr));
    if (!file_handle)
    {
        return {};
    }

    return file_handle_to_kernel_name(file_handle.get());
}

std::vector<NtdllExtensions::HandleInfo> NtdllExtensions::handles() noexcept
{
    auto get_info_result = NtQuerySystemInformationMemoryLoop(SystemExtendedHandleInformation);
    if (NT_ERROR(get_info_result.status))
    {
        return {};
    }

    auto info_ptr = reinterpret_cast<SYSTEM_HANDLE_INFORMATION_EX*>(get_info_result.memory.data());

    std::map<ULONG_PTR, HANDLE> pid_to_handle;
    std::vector<HandleInfo> result;
    std::vector<BYTE> object_info_buffer(DefaultResultBufferSize);

    std::atomic<ULONG> i = 0;
    std::atomic<ULONG_PTR> handle_count = info_ptr->NumberOfHandles;
    std::atomic<HANDLE> process_handle = nullptr;
    std::atomic<HANDLE> handle_copy = nullptr;
    ULONG previous_i = 0;

    while (i < handle_count)
    {
        previous_i = i;

        // NtQueryObject / GetFileType can hang on some handles. Offload the work and
        // kill the worker if it stalls (same approach as PowerToys File Locksmith).
        auto offload_function = std::thread([&] {
            for (; i < handle_count; i++)
            {
                process_handle = nullptr;
                handle_copy = nullptr;

                auto handle_info = info_ptr->Handles + i;
                auto pid = handle_info->UniqueProcessId;

                auto iter = pid_to_handle.find(pid);
                if (iter != pid_to_handle.end())
                {
                    process_handle = iter->second;
                }
                else
                {
                    process_handle = OpenProcess(PROCESS_DUP_HANDLE, FALSE, static_cast<DWORD>(pid));
                    if (!process_handle)
                    {
                        continue;
                    }
                    pid_to_handle[pid] = process_handle;
                }

                HANDLE local_handle_copy = nullptr;
                auto dh_result = DuplicateHandle(
                    process_handle,
                    reinterpret_cast<HANDLE>(handle_info->HandleValue),
                    GetCurrentProcess(),
                    &local_handle_copy,
                    0,
                    0,
                    DUPLICATE_SAME_ACCESS);
                if (dh_result == 0)
                {
                    continue;
                }
                handle_copy = local_handle_copy;

                ULONG return_length = 0;
                auto status = NtQueryObject(
                    handle_copy,
                    ObjectTypeInformation,
                    object_info_buffer.data(),
                    static_cast<ULONG>(object_info_buffer.size()),
                    &return_length);
                if (NT_ERROR(status))
                {
                    CloseHandle(handle_copy);
                    handle_copy = nullptr;
                    continue;
                }

                auto object_type_info = reinterpret_cast<OBJECT_TYPE_INFORMATION*>(object_info_buffer.data());
                auto type_name = unicode_to_str(object_type_info->Name);

                if (type_name == L"File")
                {
                    auto file_name = file_handle_to_kernel_name(handle_copy, object_info_buffer);
                    result.push_back(HandleInfo{ pid, handle_info->HandleValue, type_name, file_name });
                }

                CloseHandle(handle_copy);
                handle_copy = nullptr;
            }
        });

        const HANDLE worker_native = offload_function.native_handle();
        offload_function.detach();

        do
        {
            Sleep(200);
            if (i >= handle_count)
            {
                break;
            }

            if (previous_i >= i)
            {
                // HACK: unsafe; may leak. No timeout API for NtQueryObject / GetFileType.
                TerminateThread(worker_native, 1);

                if (handle_copy != nullptr)
                {
                    CloseHandle(handle_copy);
                }
                i++;
                break;
            }
            previous_i = i;
        } while (true);
    }

    for (auto [pid, handle] : pid_to_handle)
    {
        CloseHandle(handle);
    }

    return result;
}

std::wstring NtdllExtensions::pid_to_user(DWORD pid)
{
    UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process)
    {
        return {};
    }

    HANDLE raw_token = nullptr;
    if (!OpenProcessToken(process.get(), TOKEN_QUERY, &raw_token))
    {
        return {};
    }
    UniqueHandle token(raw_token);

    DWORD token_size = 0;
    const bool ok = GetTokenInformation(token.get(), TokenUser, nullptr, 0, &token_size);
    if ((!ok && GetLastError() != ERROR_INSUFFICIENT_BUFFER) || token_size == 0)
    {
        return {};
    }

    std::vector<BYTE> token_buffer(token_size);
    if (!GetTokenInformation(token.get(), TokenUser, token_buffer.data(), token_size, &token_size))
    {
        return {};
    }

    auto* user_ptr = reinterpret_cast<TOKEN_USER*>(token_buffer.data());
    PSID psid = user_ptr->User.Sid;
    DWORD user_buf_size = 0;
    DWORD domain_buf_size = 0;
    SID_NAME_USE sid_name{};
    LookupAccountSidW(nullptr, psid, nullptr, &user_buf_size, nullptr, &domain_buf_size, &sid_name);
    if (user_buf_size == 0 || domain_buf_size == 0)
    {
        return {};
    }

    std::wstring user(user_buf_size, L'\0');
    std::wstring domain(domain_buf_size, L'\0');
    if (!LookupAccountSidW(
            nullptr, psid, user.data(), &user_buf_size, domain.data(), &domain_buf_size, &sid_name))
    {
        return {};
    }

    if (!user.empty() && user.back() == L'\0')
    {
        user.pop_back();
    }
    return user;
}

std::vector<NtdllExtensions::ProcessInfo> NtdllExtensions::processes() noexcept
{
    auto get_info_result = NtQuerySystemInformationMemoryLoop(SystemProcessInformation);
    if (NT_ERROR(get_info_result.status))
    {
        return {};
    }

    std::vector<ProcessInfo> result;
    auto info_ptr = reinterpret_cast<PSYSTEM_PROCESS_INFORMATION>(get_info_result.memory.data());

    // Same walk as PowerToys: skip the first entry (typically Idle), include the last.
    while (info_ptr->NextEntryOffset)
    {
        info_ptr = reinterpret_cast<PSYSTEM_PROCESS_INFORMATION>(
            reinterpret_cast<LPBYTE>(info_ptr) + info_ptr->NextEntryOffset);

        ProcessInfo item;
        item.name = unicode_to_str(info_ptr->ImageName);
        item.pid = static_cast<DWORD>(reinterpret_cast<uintptr_t>(info_ptr->UniqueProcessId));
        item.modules = process_modules(item.pid);
        item.user = pid_to_user(item.pid);
        result.push_back(std::move(item));
    }

    return result;
}

} // namespace filelocksmith::detail
