// ---------------------------------------------------------------------------
// usn.cpp - NTFS USN change journal reader
// ---------------------------------------------------------------------------
#include "usn.h"

#include <winioctl.h>

#include <cstring>

namespace pti {
namespace usn {

#ifndef FSCTL_QUERY_USN_JOURNAL
#define FSCTL_QUERY_USN_JOURNAL CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 61, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif
#ifndef FSCTL_READ_USN_JOURNAL
#define FSCTL_READ_USN_JOURNAL CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 46, METHOD_NEITHER, FILE_ANY_ACCESS)
#endif

bool queryJournal(HANDLE volume, JournalData& out, std::string& err) {
    RawJournalData jd{};
    DWORD        bytes = 0;
    // Synchronous call on an overlapped handle: an OVERLAPPED structure is still required (a NULL
    // lpOverlapped is rejected for FILE_FLAG_OVERLAPPED), but without an hEvent the wait goes
    // through the file handle, so no event object is created for this one-shot query.
    OVERLAPPED ov{};
    bool ok = ::DeviceIoControl(volume, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, &jd, sizeof(jd),
                                &bytes, &ov) != 0;
    if (!ok && ::GetLastError() == ERROR_IO_PENDING)
        ok = ::GetOverlappedResult(volume, &ov, &bytes, TRUE) != 0;
    const DWORD error = ok ? ERROR_SUCCESS : ::GetLastError();
    if (!ok) {
        err = "FSCTL_QUERY_USN_JOURNAL failed: " + lastErrorText(error);
        return false;
    }
    if (bytes < sizeof(jd)) { err = "short journal metadata"; return false; }
    out.journalId = jd.usnJournalId;
    out.firstUsn  = jd.firstUsn;
    out.lowestValidUsn = jd.lowestValidUsn;
    out.nextUsn   = jd.nextUsn;
    return true;
}

namespace {

// One FSCTL_READ_USN_JOURNAL on a handle opened with FILE_FLAG_OVERLAPPED, issued and waited for
// synchronously: `lpOverlapped` may not be NULL for such a handle, but an OVERLAPPED without an
// hEvent makes GetOverlappedResult wait through the file handle - no event object, no cancel path.
// BytesToWaitFor stays 0, so the driver never holds the request (only the bounded replay passes use
// this; the steady-state tail is usn::Reader, which keeps one request pending per volume).
// Returns false with `err` set on failure; an empty response is not an error.
bool readOnce(HANDLE volume, ReadRequest& in, std::vector<u8>& buf, DWORD& bytes,
              std::string& err) {
    OVERLAPPED ov{};
    bytes = 0;
    if (::DeviceIoControl(volume, FSCTL_READ_USN_JOURNAL, &in, sizeof(in), buf.data(),
                          (DWORD)buf.size(), &bytes, &ov))
        return true;
    const DWORD error = ::GetLastError();
    if (error != ERROR_IO_PENDING) {
        err = "FSCTL_READ_USN_JOURNAL failed: " + lastErrorText(error);
        return false;
    }
    if (!::GetOverlappedResult(volume, &ov, &bytes, TRUE)) {
        err = "FSCTL_READ_USN_JOURNAL failed: " + lastErrorText(::GetLastError());
        return false;
    }
    return true;
}

} // namespace

bool readJournal(HANDLE volume, const JournalData& jd, i64 startUsn,
                 std::vector<Change>& out, i64* nextUsnOut, std::string& err, u32 reasonMask) {
    // METHOD_NEITHER input buffer is passed directly; pass the struct by address.
    ReadRequest in{};
    out.clear();
    if (startUsn < jd.firstUsn || startUsn < jd.lowestValidUsn) {
        err = "journal position is outside the saved window";
        return false;
    }
    in.startUsn          = startUsn;
    in.reasonMask        = reasonMask;
    in.returnOnlyOnClose = 0;
    in.timeout           = 0;
    in.bytesToWaitFor    = 0;
    in.usnJournalId      = jd.journalId;

    std::vector<u8> buf(1u << 20);
    DWORD           bytes = 0;
    if (!readOnce(volume, in, buf, bytes, err)) return false;
    if (!bytes) {                      // nothing to parse: not an error
        if (nextUsnOut) *nextUsnOut = startUsn;
        return false;
    }

    i64 next           = 0;
    u64 skippedUnknown = 0;
    if (!parseJournalBuffer(buf.data(), bytes, out, next, err, &skippedUnknown)) return false;
    if (skippedUnknown)
        logMsg("usn: skipped %llu record(s) of an unsupported journal version (only V2 is "
               "indexed)\n", (unsigned long long)skippedUnknown);
    if (next < startUsn) { err = "journal continuation moved backwards"; out.clear(); return false; }
    if (nextUsnOut) *nextUsnOut = next;
    return true;
}

bool parseJournalBuffer(const u8* data, size_t bytes, std::vector<Change>& out,
                        i64& nextUsn, std::string& err, u64* skippedUnknown) {
    if (!data || bytes < sizeof(i64)) { err = "truncated journal response"; return false; }
    i64 next = 0;
    std::memcpy(&next, data, sizeof(next));
    std::vector<Change> parsed;
    u64                 unknown = 0;
    size_t pos = sizeof(i64);
    while (pos < bytes) {
        if (bytes - pos < sizeof(UsnRecordV2)) { err = "truncated USN record"; return false; }
        UsnRecordV2 r{};
        std::memcpy(&r, data + pos, sizeof(r));
        if (r.majorVersion != 2) {
            // V3/V4 records share the {recordLength, major, minor} header, so an unknown
            // version can be skipped by length. Failing the read would drop the checkpoint and
            // rescan the volume over records this indexer does not understand anyway.
            if (r.recordLength < 8 || r.recordLength > bytes - pos || (r.recordLength & 7)) {
                err = "invalid USN record length";
                return false;
            }
            ++unknown;
            pos += r.recordLength;
            continue;
        }
        if (r.recordLength < sizeof(r) ||
            r.recordLength > bytes - pos || (r.recordLength & 7) ||
            r.fileNameOffset < sizeof(r) || (r.fileNameOffset & 1) ||
            (r.fileNameLength & 1) || r.fileNameOffset > r.recordLength ||
            r.fileNameLength > r.recordLength - r.fileNameOffset) {
            err = "invalid or unsupported USN record"; return false;
        }
        Change c;
        c.frn = r.fileReferenceNumber;
        c.parentFrn = r.parentFileReferenceNumber;
        c.usn = r.usn; c.reason = r.reason; c.attrs = r.fileAttributes;
        char nameBuf[MAX_NAME_UTF8];
        const size_t nameBytes = fileNameToUtf8(
            reinterpret_cast<const wchar_t*>(data + pos + r.fileNameOffset),
            r.fileNameLength / 2, nameBuf);
        c.name.assign(nameBuf, nameBytes);
        parsed.push_back(std::move(c));
        pos += r.recordLength;
    }
    out = std::move(parsed);
    nextUsn = next;
    if (skippedUnknown) *skippedUnknown = unknown;
    return true;
}

} // namespace usn
} // namespace pti
