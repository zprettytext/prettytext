# filelocksmith (vendored)

Standalone C++17 library that finds which processes hold a file or directory
open, ported from [PowerToys File Locksmith](https://github.com/microsoft/PowerToys)
(`FileLocksmithLibInterop`). MIT, copyright Microsoft Corporation (see `LICENSE`).

Vendored into PrettyUtils so the File Unlock webapp can scan the system handle
table through `ui/webview/messageroute/FileUnlock.cpp`. Only the library sources
are kept; the upstream CMake project, CLI example and tests are not.

Runtime deps: `kernel32`, `ntdll` (loaded at runtime), `psapi`, `advapi32`.
