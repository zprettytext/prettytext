#pragma once
// ---------------------------------------------------------------------------
// mft.h - direct NTFS $MFT parser (mimics everything.exe's ntfs.c)
// ---------------------------------------------------------------------------
#include <functional>
#include <string>
#include <vector>

#include "common.h"

namespace pti {

struct MftName {
    u64 parentFrn = 0;
    std::string name;
};

struct MftEntry {
    u64         frn = 0;          // file reference number (record# | seq<<48)
    u64         parentFrn = 0;    // parent directory FRN
    u32         attrs = 0;        // FILE_ATTRIBUTE_* from $FILE_NAME
    u64         size = 0;         // real size (files)
    u64         mtime = 0;        // FILETIME, last write
    // Number of non-DOS $FILE_NAME attributes, in the base record and in any extension
    // record; a hard link adds one. Reported as "records with several names".
    u32         nameCount = 0;
    std::string name;             // UTF-8
    std::vector<MftName> names;   // all non-DOS directory entries
};

using MftCallback = std::function<void(const MftEntry&)>;

class NtfsVolume {
public:
    NtfsVolume() = default;
    ~NtfsVolume() = default;
    NtfsVolume(const NtfsVolume&) = delete;
    NtfsVolume& operator=(const NtfsVolume&) = delete;

    // volume must be like L"\\\\.\\C:"
    bool open(const std::wstring& volume, std::string& err);
    void close();

    // Walk every in-use MFT record and invoke cb. The entry passed to cb is reused for the
    // next record: copy what has to outlive the call.
    bool enumerate(const MftCallback& cb, std::string& err);

    // Total number of $MFT record slots (in use + free) as reported by the file system.
    // It is an upper bound of what enumerate() can return and needs no scan, so the
    // builder can size its record array without a counting pass. 0 = unsupported/failed.
    u64 recordSlotCount();

    // Record numbers below this are addressed by the current run map (refreshRecordMap() when
    // the $MFT grew past it). readCurrentRecord() reports anything above as Absent.
    u64 knownRecordCount() const { return recordSize_ ? mftRealSize_ / recordSize_ : 0; }

    // Reads one $MFT record by number. The builder uses it to repair a parent link the
    // sequential scan missed (see fillVolume). False when the record is free or unparsable.
    bool readRecord(u64 recordNumber, MftEntry& out);

    enum class RecordState { Present, Absent, Error };
    // Refresh the run map before reconciling: the MFT can grow after the initial scan.
    bool refreshRecordMap(std::string& err);
    RecordState readCurrentRecord(u64 recordNumber, MftEntry& out, std::string& err);

    u32 volumeSerial() const { return volumeSerial_; }
#ifdef PRETTYTEXT_SRV_NTFS_TESTS
    using TestRecordReader = std::function<bool(u64, std::vector<u8>&)>;
    using TestPhysicalReader = std::function<bool(u64, void*, size_t)>;
    static bool testAttributeList(const u8* data, size_t size, std::vector<u64>& refs);
    bool testParseRecord(const u8* rec, u64 number, MftEntry& out, u32 size) {
        recordSize_ = size; return parseRecord(rec, number, out);
    }
    bool testParseRecordWithReaders(const u8* rec, u64 number, MftEntry& out, u32 size,
                                   u32 clusterSize, u32 bytesPerSector,
                                   const TestRecordReader& recordReader,
                                   const TestPhysicalReader& physicalReader) {
        recordSize_ = size;
        clusterSize_ = clusterSize;
        bytesPerSector_ = bytesPerSector;
        return parseRecord(rec, number, out, nullptr, nullptr, nullptr, nullptr,
                           &recordReader, &physicalReader);
    }
    bool testParseMftRuns(std::vector<std::pair<u64, u64>>& runs, u64& realSize,
                          std::string& err, u32 recordSize, u32 clusterSize,
                          u32 bytesPerSector, u64 mftLcn,
                          const TestPhysicalReader& physicalReader) {
        recordSize_ = recordSize;
        clusterSize_ = clusterSize;
        bytesPerSector_ = bytesPerSector;
        mftLcn_ = mftLcn;
        return parseMftRuns(runs, realSize, err, &physicalReader);
    }
    bool testFixup(u8* rec, u32 size, u32 sector) {
        recordSize_ = size; bytesPerSector_ = sector; return applyFixup(rec);
    }
#endif

    // What the last enumerate() saw: MFT slots, records flagged in use, records we could index,
    // and records that carry more than one $FILE_NAME (hard links - Everything lists each name,
    // we keep one row per record).
    struct EnumerateStats {
        u64 slots     = 0;
        u64 inUse     = 0;
        u64 indexed   = 0;
        u64 extensionRecords = 0; // in-use extension slots belong to a base file, not extra files
        u64 multiName = 0;
        // Why a record that is flagged in use could not be indexed.
        u64 skipNoName   = 0;   // base record and referenced extensions have no $FILE_NAME
        u64 skipDosOnly  = 0;   // only DOS 8.3 $FILE_NAME attributes
        u64 skipOther    = 0;   // has a non-DOS $FILE_NAME but could not produce a row
        // Rows that were indexed from the base record after one of its $ATTRIBUTE_LIST
        // extension records could not be read or no longer belongs to the file. The row is
        // kept with what the base record carried (possibly fewer hard links), never dropped.
        u64 partialRecords = 0;
        // In-use records whose fixup or attribute block is corrupt: skipped, not fatal.
        u64 invalidRecords = 0;
        std::vector<u64> noNameRecordNumbers; // first 16 slot numbers, for read-only diagnostics
        // Bytes of the $MFT that could not be read (bad block, or a device that went away
        // mid-scan). The records they cover are skipped as if they were free slots.
        u64 unreadableBytes = 0;
    };
    const EnumerateStats& stats() const { return stats_; }

private:
    using RecordReader = std::function<bool(u64, std::vector<u8>&)>;
    using PhysicalReader = std::function<bool(u64, void*, size_t)>;
    bool readAt(u64 offset, void* buf, size_t size) const;
    bool readMftStream(u64 offset, void* buf, size_t size) const;
    bool parseBoot(std::string& err);
    bool parseMftRuns(std::vector<std::pair<u64, u64>>& runs, u64& realSize, std::string& err,
                      const PhysicalReader* physicalReader = nullptr);
    bool parseRecord(const u8* rec, u64 recordNumber, MftEntry& out, bool* invalid = nullptr,
                     bool* sawNameAttribute = nullptr, bool* sawNonDosName = nullptr,
                     bool* extUnreadable = nullptr,
                     const RecordReader* extensionReader = nullptr,
                     const PhysicalReader* physicalReader = nullptr) const;
    // Reads one record (aligned, fixed up) without parsing it; used by the attribute-list walk.
    bool readRecordRaw(u64 recordNumber, std::vector<u8>& buf) const;
    bool applyFixup(u8* rec) const;

    FileHandle handle_;
    std::wstring volumePath_;
    u32 bytesPerSector_ = 512;
    u32 clusterSize_    = 4096;
    u32 recordSize_     = 1024;
    u32 volumeSerial_   = 0;
    u64 mftLcn_         = 0;
    u64 mftRealSize_    = 0;
    EnumerateStats stats_{};
    std::vector<std::pair<u64, u64>> mftRuns_;   // cached $MFT run list (lcns, cluster counts)
};

} // namespace pti
