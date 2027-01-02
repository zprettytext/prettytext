#pragma once
// ---------------------------------------------------------------------------
// service.h - the resident PrettyText file-index service.
//
// One command line argument only: the directory that holds the databases.
//     prettytext_srv.exe "%APPDATA%\prettytext\file_index"
//
// Everything else is fixed:
//   - databases  : <db dir>\prettytext_srv.<serial>.db     (one generation per NTFS volume)
//   - stop marker: <db dir>\prettytext_srv.stop    (kStopFileName)
//   - volumes    : every NTFS fixed/removable volume (full-disk index)
//   - pipe name  : PrettyTextSrv.<current user SID>[.<instance suffix>]
//   - client     : only <prettytext_srv dir>\PrettyText.exe, and only one client
//                  process at a time (kClientExeName); its request/response and
//                  change-stream connections share that process. The image path is
//                  verified from the OS (there is no HELLO handshake any more).
//                  Debug switch: --allow-any-client / PRETTYTEXT_SRV_ALLOW_ANY_CLIENT=1
//                  drops that check and the single-client limit. The GUI passes the switch
//                  when it launches the service (PrettyTextSrvClient::StartService).
//   - db dir     : may be omitted, then defaultDbDir() is used (the same directory the
//                  GUI passes), so the service can be started before the GUI.
//   - console    : --console mirrors the log file to a terminal and turns per-change
//                  logging on; --log-changes only turns the per-change lines on.
//
// Side-by-side builds: two PrettyText builds may run at the same time (the installed one and a
// developer build). Everything derived from the executable's own directory carries a suffix
// (ipc::instanceSuffix(): "" for the installed layout %LOCALAPPDATA%\PrettyText, else
// ".px<hash>") - the pipe name, the per-user singleton mutex and the default database
// directory - so the two never share a service, a mapping or a database.
//
// A volume is identified on the wire by its serial number (u32): MSG_USN_BATCH.volume
// and SUBSCRIBE use it, so neither side depends on drive enumeration order.
//
// The service is elevated (it reads the raw volume), so an unelevated installer or
// script cannot taskkill it. Creating the stop marker file is the documented way to
// ask a running instance to shut down gracefully; the GUI's Help menu uses
// MSG_SHUTDOWN over the pipe instead (an accepted client only), which ends in the same
// shutdown path.
//
// Startup order is fixed as well (see service.cpp):
//   1. pipe server first, so a GUI may connect at any moment and is told
//      the current phase through MSG_INDEX_STATE_ACK (State_Indexing while the database
//      is being loaded or built),
//   2. a worker thread loads/builds one generation per volume, tails every volume's
//      USN journal, and pushes every applied batch to the GUI,
//   3. the main thread runs the idle loop: fan the phase changes out to clients,
//      watch the worker and shut down when the GUI asks for it.
// ---------------------------------------------------------------------------
#include <string>

namespace pti {

// Register a service-owned file handle so its USN writes are not re-indexed.
bool registerInternalHandle(void* handle);

constexpr wchar_t kStopFileName[]  = L"prettytext_srv.stop";
// The only executable allowed to connect: the GUI next to prettytext_srv.exe.
constexpr wchar_t kClientExeName[] = L"PrettyText.exe";

// Blocks until the stop marker appears (or the process is killed). The worker thread
// keeps the index current in the meantime.
// Returns the process exit code (0 = clean shutdown).
//
// `allowAnyClient` is a debug switch: the pipe server then accepts every client process,
// allows several client processes at once.
//
// `logChanges` prints one line per applied file change (create/modify/rename/delete with the
// stored size and mtime). It is a diagnostic mode: a startup replay can log a large backlog,
// so per-batch output is capped.
int runService(const std::wstring& dbDir, bool allowAnyClient = false,
               bool logChanges = false);

// Database directory used when the command line names none: the same directory the GUI
// passes when it launches the service (%APPDATA%\prettytext\file_index, or the directory
// part of PRETTYTEXT_MMF_DB).
std::wstring defaultDbDir();

} // namespace pti
