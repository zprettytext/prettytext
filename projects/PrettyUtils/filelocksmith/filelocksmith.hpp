#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace filelocksmith {

struct ProcessLock
{
    std::wstring name;
    std::uint32_t pid = 0;
    std::wstring user;
    std::vector<std::wstring> files;
};

// Find processes that hold open handles (or loaded modules) to the given files/dirs.
// Directory paths are matched recursively. Does not enable SeDebugPrivilege.
std::vector<ProcessLock> find_locking_processes(const std::vector<std::wstring>& paths);

std::wstring process_image_path(std::uint32_t pid);

bool enable_debug_privilege() noexcept;
bool is_process_elevated() noexcept;
bool terminate_process(std::uint32_t pid) noexcept;

} // namespace filelocksmith
