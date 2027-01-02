#pragma once
// ---------------------------------------------------------------------------
//
// appendRecord: record + name -> release -> publish arenaSize/committedLength/count
// publishBatch: bump updateVersion (one version per batch)
//   tombstone()   : attrs |= 0x8000
// linkVersion: old.nextVersion = newId (append-only rename)
// ---------------------------------------------------------------------------
#include "mmf_format.h"

#include <windows.h>

#include <string>
#include <vector>

namespace pti {
namespace mmf {

class Store {
public:
    Store() = default;
    ~Store() { close(); }
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    bool create(const std::wstring& path, u64 recordsCapacity, u64 namesCapacity, u64 generation,
                u32 serial, const std::string& label, std::string& err);
    bool openForAppend(const std::wstring& path, std::string& err);
    bool openReadOnly(const std::wstring& path, std::string& err);
    void close();

    bool valid() const { return base_ != nullptr; }
    Header*       header() { return base_ ? (Header*)base_ : nullptr; }
    const Header* header() const { return base_ ? (const Header*)base_ : nullptr; }

    // Readers (GUI, python tool, verification) always use this bounds-checked view.
    const Record* record(RecId id) const {
        const Header* h = header();
        return (h && id < h->count) ? (recs() + id) : nullptr;
    }
    // Writer-only accessor. Deliberately NOT overloaded on constness: a mutable
    // Store would otherwise pick a different overload for reads and silently return
    // nullptr (that bug cost an hour).
    Record* mutableRecord(RecId id) {
        return (!readOnly_ && id < header()->count) ? (recs() + id) : nullptr;
    }
    const char* name(const Record& r) const {
        const Header* h = header();
        return (const char*)base_ + h->namesOffset + r.nameOff;
    }

    // publishBatch: bump updateVersion (one version per batch)
    bool appendRecord(u64 frn, u64 parentFrn, const std::string& nm, u32 attrs, u64 size,
                      u64 mtime, u32 parent, RecId& outId, std::string& err);
    void publishBatch();
    bool tombstone(RecId id);
    bool linkVersion(RecId oldId, RecId newId);
    // Tombstones a row and every row below it (following the parent links). The builder uses it
    // for the directory that holds the index files themselves; returns the rows tombstoned.
    u64 tombstoneSubtree(RecId root);

    bool flush(std::string& err);        // FlushViewOfFile + FlushFileBuffers

    // Extends the name arena, which sits at the tail of the file. The section size is
    // fixed at CreateFileMapping time, so the view is re-created; data already written
    // stays in the file's page cache. Builder-only: a published generation never grows,
    // because readers map a fixed size (a growth there would need a remap protocol).
    bool growNames(u64 newCapacity, std::string& err);

    std::string verify() const;
    RecId resolveLive(RecId id) const;
    // Full path of a row, or "" when the row is not reachable (an ancestor was deleted or its
    // MFT slot now belongs to another file): readers drop rows without a path. maxHops is a
    // safety bound for corrupt parent chains, not a policy limit - a real chain ends at the
    // volume root long before it.
    std::string fullPath(RecId id, u32 maxHops = 256) const;

private:
    Record*       recs() { return (Record*)((u8*)base_ + header()->recordsOffset); }
    const Record* recs() const { return (const Record*)((const u8*)base_ + header()->recordsOffset); }
    char*         names() { return (char*)base_ + header()->namesOffset; }

    HANDLE hFile_  = INVALID_HANDLE_VALUE;
    HANDLE hMap_   = INVALID_HANDLE_VALUE;
    void*  base_   = nullptr;
    bool   readOnly_ = false;
};

} // namespace mmf
} // namespace pti
