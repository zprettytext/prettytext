// ---------------------------------------------------------------------------
// main.cpp - prettytext_srv entry point.
//
//   prettytext_srv.exe [<db-dir>] [--allow-any-client] [--console | --log-changes]
//
// <db-dir> defaults to the directory the GUI passes, so the service can be started on
// its own (elevated) before the GUI. The database layout (one `prettytext_srv.<serial>.db`
// per NTFS volume) and the pipe name are fixed - see service.h.
//
// --console is the diagnostic mode: the log is mirrored to a terminal and every applied
// file change is logged with its path, size and mtime. The console itself is set up by
// svc_main.cpp (the process is windowless), so --console only has to be accepted here.
// ---------------------------------------------------------------------------
#include <windows.h>

#include <cstdlib>   // getenv, strtoul (test entries)
#include <string>

#include "common.h"
#include "service.h"

#ifdef PRETTYTEXT_SRV_ENABLE_TESTS
#include "../tests/tests.h"   // test-only code (PrettyTextSrvEnableTests=true)
#endif

namespace {

void usage() {
    pti::logMsg(
        "prettytext_srv - NTFS index service (EVCM1)\n"
        "usage: prettytext_srv.exe [<db-dir>] [--allow-any-client]\n"
        "                         [--console | --log-changes]\n"
        "  <db-dir>             directory that holds the per-volume prettytext_srv.<serial>.db\n"
        "                       files (created when missing); defaults to the directory the\n"
        "                       GUI uses, so the service can be started on its own first\n"
        "  --allow-any-client   debug only: accept every client process and allow several\n"
        "                       clients at once (same as PRETTYTEXT_SRV_ALLOW_ANY_CLIENT=1)\n"
        "  --console            mirror the log to a terminal (the shell's console when there\n"
        "                       is one, else a new console window) and log one line per file\n"
        "                       change; the log file next to the database is still written\n"
        "  --log-changes        log one line per applied file change without the terminal:\n"
        "                       action, path, size, mtime, usn and reason\n");
}

// True when the environment asks for the debug mode (any value except empty/"0").
bool envAllowAnyClient() {
    const char* v = std::getenv("PRETTYTEXT_SRV_ALLOW_ANY_CLIENT");
    return nullptr != v && v[0] != '\0' && v[0] != '0';
}

} // namespace

extern "C" int prettytextSrvMain(int argc, char** argv) {
    ::SetConsoleOutputCP(CP_UTF8);

#ifdef PRETTYTEXT_SRV_ENABLE_TESTS
    // Dev-only entries. A normal build has none of this (see PrettyTextSrvEnableTests in the
    // vcxproj), so the shipped CLI stays "one argument".
    if (argc >= 2) {
        const std::string a = argv[1];
        if (a == "--test-db" && argc >= 3)
            return pti::tests::runMatchBench(pti::toWide(argv[2]));
        if (a == "--test-sort" && argc >= 3)
            return pti::tests::runSortBench(pti::toWide(argv[2]));
        if (a == "--tests" || a == "--tests-verbose") {
            int records = 4000;
            if (argc >= 4 && std::string(argv[2]) == "--test-records")
                records = (int)std::strtoul(argv[3], nullptr, 10);
            return pti::tests::runMmf((pti::u32)records, a == "--tests-verbose");
        }
    }
#endif

    // An optional database directory (defaulted to the directory the GUI uses, so the
    // service can be started on its own before the GUI) and the debug switches that let
    // any client connect and/or make the service log what it applies. A plain
    // `prettytext_srv.exe <db-dir>` keeps working.
    std::wstring dbDir;
    bool         allowAnyClient = envAllowAnyClient();
    bool         console        = false;
    bool         logChanges     = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--allow-any-client") {
            allowAnyClient = true;
        } else if (a == "--console") {
            console = true;
        } else if (a == "--log-changes") {
            logChanges = true;
        } else if (!a.empty() && a[0] != '-' && dbDir.empty()) {
            dbDir = pti::toWide(a);
        } else {
            pti::logMsg("prettytext_srv: unexpected argument '%s'\n", a.c_str());
            usage();
            return 1;
        }
    }
    // Watching the service run is what --console is for, so the change lines come with it.
    if (console) logChanges = true;
    if (dbDir.empty()) dbDir = pti::defaultDbDir();
    return pti::runService(dbDir, allowAnyClient, logChanges);
}

#ifndef PRETTYTEXT_SRV_NO_CONSOLE_MAIN
int main(int argc, char** argv) { return prettytextSrvMain(argc, argv); }
#endif
