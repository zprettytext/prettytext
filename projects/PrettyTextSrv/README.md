# Build and integration test tools

Windows requires CMake 3.20+, the MSVC C++ toolchain and Windows SDK. From an x64 Visual Studio 2022 Developer PowerShell:

```powershell
cmake -S . -B build -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

The default build includes a windowless `prettytext_srv.exe` and the console test runner `prettytext_tests.exe`. Set `-DBUILD_TESTING=OFF` to omit the latter. The existing MMF regression runs without administrator privileges or raw volume access. Python 3 is optional for building; when present, CTest also runs the protocol tests.

## Two builds side by side

The installed build (`%LOCALAPPDATA%\PrettyText`) and a build from this tree use *different*
instances: the pipe name, the per-user singleton mutex and the default database directory all
carry a suffix derived from the executable's directory (`ipc::instanceSuffix()`), `""` for the
installed layout and e.g. `.px4985668b` for `<repo>\bin\Release\x64`. So the developer build gets

```text
pipe     \\.\pipe\PrettyTextSrv.<sid>.px4985668b
mutex    Local\PrettyTextSrv.<sid>.px4985668b
index    %APPDATA%\prettytext\file_index.px4985668b
log      %APPDATA%\prettytext\file_index.px4985668b\prettytext_srv.log
```

and leaves the installed build's `file_index` untouched (a fresh directory is indexed once, ~20 s).
`PRETTYTEXT_MMF_DB` still sets a directory explicitly, without a suffix. Pass the exact pipe name
(the service prints it as `pipe=\\.\pipe\...`) to the python client with `--pipe`.

## Diagnostic terminal

The service is a windowless, GUI-subsystem process. Run it from an elevated terminal with
`prettytext_srv.exe --console` to mirror the log file to the terminal and to log one line per
applied file change (create/modify/rename/delete with path, size, local mtime, usn and reason):

```text
prettytext_srv.exe --console D:\ddd\PrettyTextSrv\build-sln\test-db
[svc] --console: log mirrored to the terminal
[svc] C: update file "aaa.txt"  path=D:\work\out\aaa.txt  size=4096 mtime=2024-05-01 12:00:05.900 usn=51240 reason=0x1
```

The log file (`<db dir>\prettytext_srv.log`) is still written. `--log-changes` enables the
per-change lines without a terminal. The terminal and the file receive the same lines, capped at
200 change lines per batch; a startup replay logs a folded remainder instead.

## Indexing a single volume

By default every NTFS fixed/removable volume is indexed (one generation file per volume). To
restrict the service to specific drive letters, pass `--volume`:

```text
prettytext_srv.exe --console --volume D <db dir>
prettytext_srv.exe --volume D,E <db dir>
set PRETTYTEXT_SRV_VOLUMES=D
```

`PRETTYTEXT_SRV_VOLUMES` is the default for `--volume` (useful when the GUI launches the
service, since it passes only the database directory). A filtered-out volume gets no generation
file and no USN reader, so it does not appear in the index and the GUI does not show it. The
filter applies at startup (a drive added later still needs a restart), and the letters must name
NTFS volumes - a filter that matches nothing fails the startup with
`--volume ... matched nothing`.

The per-change lines currently carry a **test filter**: `kNameFilter = "aaa"` in `service.cpp`
limits them to names containing `aaa` (a rename matches on either side). Remove the constant and
the `nameMatches()` check in `logBatchChanges()` to log every change.

## Python IPC client

`tools/prettytext_client.py` uses only the Python standard library. The server authenticates the executable path, so Python can connect only while the service runs in its `--allow-any-client` debug mode. The GUI never enables it; start the service by hand with the flag, or set `PRETTYTEXT_SRV_ALLOW_ANY_CLIENT=1` for a service launched in an isolated test environment. This disables the client identity check: use it only in an isolated test environment. Raw-volume indexing normally requires elevation. The pipe name is shown in the server log and contains the service user's SID.

```powershell
python tools/prettytext_client.py
python tools/prettytext_client.py --db-dir D:\ddd\PrettyTextSrv\build-sln\test-db --limit 100
```

The module also exposes `Client` for tests: `hello`, `state`, `subscribe`, `foreground`, and `next_event`. Subscribe takes `(volume_serial, journal_id, update_version)` tuples; inspect the returned resync mask before relying on changes. A zero-volume subscription receives future broadcasts. Messages can contain filenames; handle output as sensitive data. The pipe protocol provides no server-side search request: search clients read the per-volume mapped index themselves. The interactive search client opens published EVCM1 files read-only, subscribes to changes, and scans current mapped records on each query. Enter keywords separated by spaces, or a path fragment containing a slash; use :quit to exit. Search is case-insensitive and limited to 100 results by default. Large volumes can take several seconds per query. Use state or watch for protocol diagnostics. A disconnected client must be restarted. If the service replaces a generation file, restart the client to remap it.
