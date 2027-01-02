#include "filelocksmith.hpp"

#include "ntdll_extensions.hpp"
#include "unique_handle.hpp"

#include <Psapi.h>

#include <map>
#include <set>
#include <string_view>

#pragma comment(lib, "Psapi.lib")

namespace filelocksmith {
namespace {

bool is_directory(const std::wstring& path)
{
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

constexpr bool starts_with(std::wstring_view whole, std::wstring_view part)
{
    return whole.size() >= part.size() && whole.substr(0, part.size()) == part;
}

} // namespace

std::vector<ProcessLock> find_locking_processes(const std::vector<std::wstring>& paths)
{
    detail::NtdllExtensions nt_ext;

    std::map<std::wstring, std::wstring> kernel_names_files;
    std::map<std::wstring, std::wstring> kernel_names_dirs;

    for (const auto& path : paths)
    {
        auto kernel_path = nt_ext.path_to_kernel_name(path.c_str());
        if (!kernel_path.empty())
        {
            (is_directory(path) ? kernel_names_dirs : kernel_names_files)[kernel_path] = path;
        }
    }

    std::map<ULONG_PTR, std::set<std::wstring>> pid_files;

    auto kernel_paths_contain = [&](const std::wstring& kernel_name) -> std::wstring {
        if (auto it = kernel_names_files.find(kernel_name); it != kernel_names_files.end())
        {
            return it->second;
        }

        if (auto it = kernel_names_dirs.find(kernel_name); it != kernel_names_dirs.end())
        {
            return it->second;
        }

        for (const auto& [dir_kernel_name, dir_path] : kernel_names_dirs)
        {
            const std::wstring prefix =
                dir_kernel_name
                + ((dir_kernel_name.length() > 0 && dir_kernel_name.back() != L'\\') ? L"\\" : L"");
            if (starts_with(kernel_name, prefix))
            {
                return dir_path + kernel_name.substr(dir_kernel_name.size());
            }
        }

        return {};
    };

    for (const auto& handle_info : nt_ext.handles())
    {
        if (handle_info.type_name == L"File")
        {
            auto path = kernel_paths_contain(handle_info.kernel_file_name);
            if (!path.empty())
            {
                pid_files[handle_info.pid].insert(std::move(path));
            }
        }
    }

    auto processes = nt_ext.processes();

    for (const auto& process : processes)
    {
        for (const auto& path : process.modules)
        {
            auto kernel_name = nt_ext.path_to_kernel_name(path.c_str());
            auto found_path = kernel_paths_contain(kernel_name);
            if (!found_path.empty())
            {
                pid_files[process.pid].insert(std::move(found_path));
            }
        }
    }

    std::vector<ProcessLock> result;
    for (const auto& process_info : processes)
    {
        if (auto it = pid_files.find(process_info.pid); it != pid_files.end())
        {
            result.push_back(ProcessLock{
                process_info.name,
                process_info.pid,
                process_info.user,
                std::vector<std::wstring>(it->second.begin(), it->second.end()) });
        }
    }

    return result;
}

std::wstring process_image_path(std::uint32_t pid)
{
    detail::UniqueHandle process(
        OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, static_cast<DWORD>(pid)));
    if (!process)
    {
        return {};
    }

    constexpr size_t LongMaxPathSize = 65536;
    std::wstring result(LongMaxPathSize, L'\0');
    auto length = GetModuleFileNameExW(
        process.get(), nullptr, result.data(), static_cast<DWORD>(result.size()));
    result.resize(length);
    return result;
}

} // namespace filelocksmith
