#pragma once
// ---------------------------------------------------------------------------
// tests.h - automated regression tests for the EVCM1 mapping.
//
// Test-only code: it lives in tests/ and is compiled only when the project is
// built with PrettyTextSrvEnableTests=true (see PrettyTextSrv.vcxproj), which defines
// PRETTYTEXT_SRV_ENABLE_TESTS. A normal build does not compile or link any of this.
//
// Runs entirely unprivileged: every generation is built in the temp directory and
// no volume is touched. Invoked as `prettytext_srv --tests [--test-records N]`.
// ---------------------------------------------------------------------------
#ifdef PRETTYTEXT_SRV_ENABLE_TESTS

#include "common.h"

namespace pti {
namespace tests {

// Returns the number of failed checks (0 = all good).
// Covers Store / Applier / ClientIndex / BlockIndex / builder / exclusion / compaction.
int runMmf(u32 records, bool verbose);

// Matcher benchmark over one generation file: production matcher vs BMH vs AVX2, plus the
// memory-only floor. Read-only, unprivileged; prints a table and returns 0.
int runMatchBench(const std::wstring& dbPath);

// Sorting pipeline benchmark over one generation file: the current comparator-based
// partial_sort vs decorate + top-K + multithreaded sort. Read-only; returns 0.
int runSortBench(const std::wstring& dbPath);

} // namespace tests
} // namespace pti

#endif // PRETTYTEXT_SRV_ENABLE_TESTS
