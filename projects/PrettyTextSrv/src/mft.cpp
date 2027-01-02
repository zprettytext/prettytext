// ---------------------------------------------------------------------------
// mft.cpp - NTFS $MFT parser
// ---------------------------------------------------------------------------
#include "mft.h"
#include "ntfs_stream.h"

#include <winioctl.h>   // FSCTL_GET_NTFS_VOLUME_DATA (NTFS_VOLUME_DATA_BUFFER)

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace pti {

namespace {

constexpr u32 ATTR_STANDARD_INFO = 0x10;
constexpr u32 ATTR_ATTRIBUTE_LIST = 0x20;
constexpr u32 ATTR_FILE_NAME     = 0x30;
constexpr u32 ATTR_DATA          = 0x80;
constexpr u32 ATTR_END           = 0xFFFFFFFF;

inline u16 rd16(const u8* p) { u16 v; std::memcpy(&v, p, 2); return v; }
inline u32 rd32(const u8* p) { u32 v; std::memcpy(&v, p, 4); return v; }
inline u64 rd64(const u8* p) { u64 v; std::memcpy(&v, p, 8); return v; }

inline u64 rdLE(const u8* p, int n) {
    u64 v = 0;
    for (int i = 0; i < n; ++i) v |= (u64)p[i] << (8 * i);
    return v;
}
inline i64 rdSignedLE(const u8* p, int n) {
    if (n == 0) return 0;
    u64 v = rdLE(p, n);
    if (n < 8 && (p[n - 1] & 0x80)) v |= (~0ull) << (8 * n);   // sign extend
    return (i64)v;
}

// One non-sparse run of the $MFT data stream.
struct Extent {
    u64 lcn;        // physical cluster
    u64 clusters;   // run length in clusters
    i64 vcn;        // starting virtual cluster
};

// Decode a NTFS mapping-pairs run list into extents.
bool decodeRunList(const u8* attr, u32 attrLen, u16 runOff, i64 startVcn,
                   std::vector<Extent>& out) {
    if (runOff >= attrLen) return false;
    const u8* p = attr + runOff;
    const u8* end = attr + attrLen;
    i64 prev = 0, vcn = startVcn;
    while (p < end && *p != 0) {
        u8 hdr = *p++;
        int lenSize = hdr & 0x0F;
        int offSize = hdr >> 4;
        if (lenSize == 0 || lenSize > 8 || offSize > 8 || size_t(end - p) < size_t(lenSize)) return false;
        u64 runLen = rdLE(p, lenSize);
        p += lenSize;
        i64 delta = 0;
        if (offSize > 0) {
            if (size_t(end - p) < size_t(offSize)) return false;
            delta = rdSignedLE(p, offSize);
            p += offSize;
        }
        if (runLen == 0 || runLen > u64(std::numeric_limits<i64>::max()) ||
            vcn > std::numeric_limits<i64>::max() - (i64)runLen ||
            (delta > 0 && prev > std::numeric_limits<i64>::max() - delta) ||
            (delta < 0 && prev < std::numeric_limits<i64>::min() - delta)) return false;
        i64 lcn = prev + delta;
        if (offSize && lcn < 0) return false;
        prev = lcn;
        if (offSize > 0 && runLen > 0) out.push_back({ (u64)lcn, runLen, vcn });
        vcn += (i64)runLen;
    }
    return p < end && *p == 0;
}

// Map a byte offset inside the $MFT data stream to a physical volume offset.
bool mapStreamOffset(const std::vector<Extent>& ex, u64 clusterSize, u64 offset, u64& phys) {
    const u64 vcn = offset / clusterSize;
    const u64 inClus = offset % clusterSize;
    for (const auto& e : ex) {
        if (vcn >= (u64)e.vcn && vcn < (u64)e.vcn + e.clusters) {
            phys = (e.lcn + (vcn - (u64)e.vcn)) * clusterSize + inClus;
            return true;
        }
    }
    return false;
}

template<class Read, class Visit>
bool walkAttributeListStream(u64 totalSize, Read&& read, Visit&& visit) {
    constexpr size_t kChunkSize = 64u << 10;
    constexpr size_t kMaxEntrySize = 768; // fixed header + max UTF-16 name, rounded to 8 bytes
    std::array<u8, kChunkSize + kMaxEntrySize> window{};
    u64 readOffset = 0;
    u64 parsedBytes = 0;
    size_t carry = 0;

    while (readOffset < totalSize) {
        const size_t request = (size_t)std::min<u64>(kChunkSize, totalSize - readOffset);
        if (!read(readOffset, window.data() + carry, request)) return false;
        readOffset += request;
        const size_t available = carry + request;
        size_t pos = 0;

        while (available - pos >= 0x1a) {
            const u8* entry = window.data() + pos;
            const u16 length = rd16(entry + 4);
            const u8 nameLength = entry[6];
            const u8 nameOffset = entry[7];
            if (length < 0x1a || (length & 7) != 0 || length > kMaxEntrySize ||
                length > totalSize - parsedBytes) return false;
            if (nameLength && (nameOffset < 0x1a || nameOffset > length ||
                (u32)nameLength * 2 > (u32)length - nameOffset)) return false;
            if (length > available - pos) break;
            if (!visit(entry, length)) return false;
            pos += length;
            parsedBytes += length;
        }

        carry = available - pos;
        if (carry > kMaxEntrySize || (readOffset == totalSize && carry != 0)) return false;
        if (carry) std::memmove(window.data(), window.data() + pos, carry);
    }
    return parsedBytes == totalSize && carry == 0;
}

bool collectAttributeReferences(const u8* data, size_t size, std::vector<u64>& refs) {
    std::vector<u64> collected;
    const auto read = [data, size](u64 offset, u8* dst, size_t length) {
        if (offset > size || length > size - (size_t)offset) return false;
        if (length) std::memcpy(dst, data + (size_t)offset, length);
        return true;
    };
    const auto visit = [&collected](const u8* entry, u16) {
        const u32 type = rd32(entry);
        if (type == ATTR_FILE_NAME || type == ATTR_DATA)
            collected.push_back(rd64(entry + 0x10));
        return true;
    };
    if (!walkAttributeListStream(size, read, visit)) return false;
    refs.insert(refs.end(), collected.begin(), collected.end());
    return true;
}

// Reject malformed attribute headers and values before any record-specific access.
bool validAttributes(const u8* rec, u32 size) {
    u32 off = rd16(rec + 0x14);
    if (off < 0x18 || off > size - 4) return false;
    while (off <= size - 4) {
        const u32 type = rd32(rec + off);
        if (type == ATTR_END) return true;
        if (size - off < 24) return false;
        const u32 len = rd32(rec + off + 4);
        if (len < 24 || len > size - off) return false;
        const bool nonResident = rec[off + 8] != 0;
        if (nonResident) {
            if (len < 0x40) return false;
        } else {
            const u32 valueLen = rd32(rec + off + 0x10);
            const u16 valueOff = rd16(rec + off + 0x14);
            if (valueOff < 24 || valueOff > len || valueLen > len - valueOff) return false;
            if (type == ATTR_FILE_NAME) {
                if (valueLen < 0x42 || (u32)rec[off + valueOff + 0x40] * 2 > valueLen - 0x42) return false;
            }
        }
        off += len;
    }
    return false;
}

} // namespace

#ifdef PRETTYTEXT_SRV_NTFS_TESTS
bool NtfsVolume::testAttributeList(const u8* data, size_t size, std::vector<u64>& refs) {
    return collectAttributeReferences(data, size, refs);
}
#endif

bool NtfsVolume::open(const std::wstring& volume, std::string& err) {
    close();
    volumePath_ = volume;
    // NOTE: do NOT use FILE_FLAG_NO_BUFFERING here. Unbuffered reads require
    // sector-aligned buffers and offsets; the boot / MFT buffers are not
    // guaranteed aligned, which returns garbage or fails. SEQUENTIAL_SCAN is
    // enough to keep the MFT walk fast.
    handle_.h = ::CreateFileW(volume.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (!handle_.valid()) {
        err = "open " + toUtf8(volume) +
              " failed: " + lastErrorText(::GetLastError()) +
              " (administrator privileges are required to read a raw volume)";
        return false;
    }
    if (!parseBoot(err)) { close(); return false; }
    return true;
}

void NtfsVolume::close() {
    handle_.close();
}

bool NtfsVolume::readAt(u64 offset, void* buf, size_t size) const {
    LARGE_INTEGER li;
    li.QuadPart = (LONGLONG)offset;
    if (!::SetFilePointerEx(handle_.h, li, nullptr, FILE_BEGIN)) return false;
    u8* p = (u8*)buf;
    size_t left = size;
    while (left > 0) {
        DWORD got = 0;
        DWORD want = (DWORD)std::min<size_t>(left, 1u << 20);
        if (!::ReadFile(handle_.h, p, want, &got, nullptr) || got == 0) return false;
        p += got;
        left -= got;
    }
    return true;
}

bool NtfsVolume::parseBoot(std::string& err) {
    u8 boot[512];
    if (!readAt(0, boot, sizeof(boot))) {
        err = "read boot sector failed: " + lastErrorText(::GetLastError());
        return false;
    }
    // NTFS OEM ID "NTFS    " lives at offset 3 (after the 3-byte jump EB 52 90).
    if (std::memcmp(boot + 3, "NTFS    ", 8) != 0) {
        char hex[64] = { 0 };
        int n = 0;
        for (int i = 0; i < 16 && n < (int)sizeof(hex) - 4; ++i)
            n += std::snprintf(hex + n, sizeof(hex) - n, "%02X ", boot[i]);
        std::string fs = "unknown";
        std::wstring drive = volumePath_;
        const size_t p = drive.rfind(L':');
        if (p != std::wstring::npos) drive = drive.substr(0, p + 1);
        if (!drive.empty() && drive.back() != L'\\') drive += L'\\';
        wchar_t fsName[MAX_PATH] = { 0 };
        if (::GetVolumeInformationW(drive.c_str(), nullptr, 0, nullptr, nullptr, nullptr,
                                    fsName, MAX_PATH))
            fs = toUtf8(fsName);
        err = "not an NTFS volume (filesystem=" + fs + ", boot[0..15]=" + hex + ")";
        return false;
    }

    bytesPerSector_ = rd16(boot + 0x0B);
    u8 sectorsPerCluster = boot[0x0D];
    if (bytesPerSector_ < 256 || bytesPerSector_ > 4096 || sectorsPerCluster == 0) {
        err = "invalid NTFS boot sector";
        return false;
    }
    clusterSize_ = (u32)bytesPerSector_ * sectorsPerCluster;
    mftLcn_ = rd64(boot + 0x30);
    volumeSerial_ = rd32(boot + 0x48);

    i8 clustersPerRecord = (i8)boot[0x40];
    if (clustersPerRecord > 0)
        recordSize_ = (u32)clustersPerRecord * clusterSize_;
    else {
        if (clustersPerRecord >= 0 || clustersPerRecord < -16) { err = "invalid MFT record exponent"; return false; }
        recordSize_ = 1u << (u32)(-clustersPerRecord);
    }

    if (recordSize_ < 256 || recordSize_ > 65536) { err = "invalid MFT record size"; return false; }
    return true;
}

bool NtfsVolume::parseMftRuns(std::vector<std::pair<u64, u64>>& runs, u64& realSize,
                              std::string& err, const PhysicalReader* physicalReader) {
    std::vector<Extent> extents;
    std::vector<u8> base;
    const PhysicalReader readPhysical = physicalReader ? *physicalReader :
        PhysicalReader([this](u64 offset, void* data, size_t size) {
            return readAt(offset, data, size);
        });

    auto readMftRecord = [&](u64 recNum, std::vector<u8>& buf) -> bool {
        buf.assign(recordSize_, 0);
        if (extents.empty()) {
            if (recNum != 0) return false;
            if (!readPhysical(mftLcn_ * clusterSize_, buf.data(), recordSize_)) return false;
        } else {
            u64 phys = 0;
            const u64 offset = recNum * (u64)recordSize_;
            if (!mapStreamOffset(extents, clusterSize_, offset, phys)) return false;
            bool fits = false;
            for (const auto& e : extents) {
                const u64 start = (u64)e.vcn * clusterSize_;
                const u64 length = e.clusters * clusterSize_;
                if (offset >= start && offset - start <= length && recordSize_ <= length - (offset - start)) { fits = true; break; }
            }
            if (!fits || !readPhysical(phys, buf.data(), recordSize_)) return false;
        }
        if (std::memcmp(buf.data(), "FILE", 4) != 0) return false;
        return applyFixup(buf.data()) && validAttributes(buf.data(), recordSize_);
    };

    if (!readMftRecord(0, base)) { err = "read $MFT record 0 failed"; return false; }

    // 1) Collect every unnamed, non-resident $DATA extent in the base record.
    std::vector<u8> attrListValue;      // resident $ATTRIBUTE_LIST bytes
    bool haveAttrList = false;
    bool attrListNonResident = false;
    u64   attrListAllocatedSize = 0;
    u64   attrListRealSize = 0;
    std::vector<Extent> attrListExtents;
    i64   attrListVcn = 0;

    {
        const u16 attrOff = rd16(base.data() + 0x14);
        u32 off = attrOff;
        while (off + 8 <= recordSize_) {
            u32 type = rd32(base.data() + off);
            if (type == ATTR_END) break;
            u32 len = rd32(base.data() + off + 4);
            if (len < 24 || len > recordSize_ - off) { err = "invalid MFT attribute"; return false; }
            const u8 nonResident = base[off + 8];
            if (nonResident && len < 0x40) { err = "short nonresident attribute"; return false; }
            const u8 nameLen = base[off + 9];

            if (type == ATTR_DATA && !nonResident && nameLen == 0) {
                // An $MFT smaller than one record cannot exist, so a resident data stream here
                // means the record was not what we think it is: reject it with the reason.
                err = "resident $MFT data stream is not supported";
                return false;
            } else if (type == ATTR_DATA && nonResident && nameLen == 0) {
                const i64 lowestVcn = (i64)rd64(base.data() + off + 0x10);
                const u64 rs = rd64(base.data() + off + 0x30);
                if (rs) realSize = rs;
                if (!decodeRunList(base.data() + off, len, rd16(base.data() + off + 0x20),
                              lowestVcn, extents)) { err = "invalid MFT data runlist"; return false; }
            } else if (type == ATTR_ATTRIBUTE_LIST && !nonResident) {
                const u32 valLen = rd32(base.data() + off + 0x10);
                const u16 valOff = rd16(base.data() + off + 0x14);
                if (valOff <= len && valLen <= len - valOff) {
                    attrListValue.assign(base.begin() + off + valOff,
                                         base.begin() + off + valOff + valLen);
                    haveAttrList = true;
                } else { err = "invalid MFT attribute list bounds"; return false; }
            } else if (type == ATTR_ATTRIBUTE_LIST && nonResident) {
                attrListAllocatedSize = rd64(base.data() + off + 0x28);
                attrListRealSize = rd64(base.data() + off + 0x30);
                attrListVcn = (i64)rd64(base.data() + off + 0x10);
                if (!decodeRunList(base.data() + off, len, rd16(base.data() + off + 0x20),
                              attrListVcn, attrListExtents)) { err = "invalid attribute list runlist"; return false; }
                haveAttrList = true;
                attrListNonResident = true;
            }
            off += len;
        }
    }

    if (extents.empty() || !realSize || realSize % recordSize_) { err = "missing or invalid MFT data size or run list"; return false; }

    // 2) If an $ATTRIBUTE_LIST exists, pull $DATA extents from extension records.
    //    (This is what makes large / fragmented volumes index completely.)
    if (haveAttrList) {
        auto visitEntry = [&](const u8* entry, u16) {
            const u32 type = rd32(entry);
            const u8 nameLen = entry[6];
            const u64 fileRef = rd64(entry + 0x10);
            const u64 recNum = fileRef & 0x0000FFFFFFFFFFFFull;
            const i64 lowestVcn = (i64)rd64(entry + 0x08);
            if (type != ATTR_DATA || nameLen != 0 || recNum == 0) return true;
            if (lowestVcn < 0) {
                err = "negative MFT extent VCN in attribute list";
                return false;
            }

            // Skip VCN ranges already covered by the base record or a prior extension.
            bool covered = false;
            for (const auto& extent : extents) {
                if (lowestVcn >= extent.vcn && lowestVcn < extent.vcn + (i64)extent.clusters) {
                    covered = true;
                    break;
                }
            }
            if (covered) return true;

            std::vector<u8> ext;
            if (!readMftRecord(recNum, ext) ||
                rd16(ext.data() + 0x10) != (u16)(fileRef >> 48) ||
                rd64(ext.data() + 0x20) != ((u64)rd16(base.data() + 0x10) << 48)) {
                err = "invalid or unreadable MFT extension reference";
                return false;
            }

            const u16 attrId = rd16(entry + 0x18);
            const u16 attrOffset = rd16(ext.data() + 0x14);
            bool found = false;
            u32 off = attrOffset;
            while (off + 8 <= recordSize_) {
                const u32 attrType = rd32(ext.data() + off);
                if (attrType == ATTR_END) break;
                const u32 attrLength = rd32(ext.data() + off + 4);
                if (attrLength < 24 || attrLength > recordSize_ - off) {
                    err = "invalid MFT extension attribute";
                    return false;
                }
                if (attrType == ATTR_DATA && ext[off + 8] && ext[off + 9] == 0 &&
                    rd16(ext.data() + off + 0x0e) == attrId &&
                    (i64)rd64(ext.data() + off + 0x10) == lowestVcn) {
                    if (attrLength < 0x40 || !decodeRunList(ext.data() + off, attrLength,
                            rd16(ext.data() + off + 0x20), lowestVcn, extents)) {
                        err = "invalid MFT extension runlist";
                        return false;
                    }
                    found = true;
                    break;
                }
                off += attrLength;
            }
            if (!found) {
                err = "MFT extension attribute not found";
                return false;
            }
            return true;
        };

        bool listOk = false;
        if (!attrListNonResident) {
            const auto readResident = [&attrListValue](u64 offset, u8* dst, size_t size) {
                if (offset > attrListValue.size() || size > attrListValue.size() - (size_t)offset)
                    return false;
                if (size) std::memcpy(dst, attrListValue.data() + (size_t)offset, size);
                return true;
            };
            listOk = walkAttributeListStream(attrListValue.size(), readResident, visitEntry);
        } else {
            if (attrListVcn < 0 || attrListRealSize > attrListAllocatedSize) {
                err = "invalid MFT attribute list size";
                return false;
            }
            std::sort(attrListExtents.begin(), attrListExtents.end(),
                      [](const Extent& a, const Extent& b) { return a.vcn < b.vcn; });
            std::vector<std::pair<u64, u64>> attrListRuns;
            u64 coveredClusters = 0;
            for (const auto& extent : attrListExtents) {
                if (extent.vcn < 0 || coveredClusters > std::numeric_limits<u64>::max() - (u64)attrListVcn ||
                    (u64)extent.vcn != (u64)attrListVcn + coveredClusters ||
                    extent.clusters > std::numeric_limits<u64>::max() - coveredClusters) {
                    err = "MFT attribute list runs have a gap or overflow";
                    return false;
                }
                coveredClusters += extent.clusters;
                attrListRuns.emplace_back(extent.lcn, extent.clusters);
            }
            if (coveredClusters > std::numeric_limits<u64>::max() / clusterSize_ ||
                attrListRealSize > coveredClusters * clusterSize_ ||
                attrListAllocatedSize > coveredClusters * clusterSize_) {
                err = "MFT attribute list exceeds run coverage";
                return false;
            }
            const auto readLogical = [&](u64 offset, u8* dst, size_t size) {
                return readNtfsStream(attrListRuns, clusterSize_, offset, dst, size,
                    [&](u64 physical, u8* output, size_t length) {
                        return readPhysical(physical, output, length);
                    });
            };
            listOk = walkAttributeListStream(attrListRealSize, readLogical, visitEntry);
        }
        if (!listOk) {
            if (err.empty()) err = "invalid or unreadable MFT attribute list";
            return false;
        }
    }

    // 3) Order by VCN and merge; verify coverage against the $DATA real size.
    std::sort(extents.begin(), extents.end(),
              [](const Extent& a, const Extent& b) { return a.vcn < b.vcn; });
    runs.clear();
    u64 coveredClusters = 0;
    for (const auto& e : extents) {
        if (e.vcn < 0 || (u64)e.vcn != coveredClusters || e.clusters > std::numeric_limits<u64>::max() - coveredClusters || e.lcn > std::numeric_limits<u64>::max() - e.clusters || e.lcn + e.clusters > std::numeric_limits<u64>::max() / clusterSize_) { err = "MFT runs have gap, overlap, or overflow"; return false; }
        if (!runs.empty() && runs.back().first + runs.back().second == e.lcn) {
            runs.back().second += e.clusters;                 // merge contiguous
        } else {
            runs.emplace_back(e.lcn, e.clusters);
        }
        coveredClusters += e.clusters;
    }

    if (realSize) {
        const u64 expected = realSize / clusterSize_ + (realSize % clusterSize_ != 0);
        if (coveredClusters < expected) {
            err = "incomplete MFT run coverage";
            return false;
        } else {
            logMsg("$MFT: %zu run(s), %llu clusters covered\n",
                   runs.size(), (unsigned long long)coveredClusters);
        }
    }
    return !runs.empty();
}

bool NtfsVolume::applyFixup(u8* rec) const {
    const u16 usaOff = rd16(rec + 4), usaCount = rd16(rec + 6);
    if (bytesPerSector_ < 2 || recordSize_ % bytesPerSector_ ||
        usaCount != recordSize_ / bytesPerSector_ + 1 ||
        usaOff > recordSize_ || (u32)usaCount * 2 > recordSize_ - usaOff) return false;
    const u16 usn = rd16(rec + usaOff);
    for (u32 i = 1; i < usaCount; ++i)
        if (rd16(rec + i * bytesPerSector_ - 2) != usn) return false;
    for (u32 i = 1; i < usaCount; ++i)
        std::memcpy(rec + i * bytesPerSector_ - 2, rec + usaOff + i * 2, 2);
    return true;
}

bool NtfsVolume::parseRecord(const u8* rec, u64 recordNumber, MftEntry& out, bool* invalid,
                             bool* sawNameAttribute, bool* sawNonDosName, bool* extUnreadable,
                             const RecordReader* extensionReader,
                             const PhysicalReader* physicalReader) const {
    if (invalid) *invalid = false;
    if (sawNameAttribute) *sawNameAttribute = false;
    if (sawNonDosName) *sawNonDosName = false;
    if (extUnreadable) *extUnreadable = false;
    if (std::memcmp(rec, "FILE", 4) != 0) return false;
    const u16 flags = rd16(rec + 0x16);
    if (!(flags & 0x0001)) return false;            // not in use
    if (rd64(rec + 0x20) != 0) return false;       // extension records belong to the base file

    // enumerate() hands the same entry back for every record, so a field that this record
    // does not carry must not keep the previous record's value. name.clear() keeps the
    // capacity, which lets the name conversion below reuse its buffer.
    out.parentFrn = 0;
    out.attrs     = 0;
    out.size      = 0;
    out.mtime     = 0;
    out.nameCount = 0;
    out.name.clear();
    out.names.clear();

    const u16 seq = rd16(rec + 0x10);
    out.frn = (recordNumber & 0x0000FFFFFFFFFFFFull) | ((u64)seq << 48);

    bool haveName    = false;
    bool nameIsWin32 = false;
    u64  nameSize    = 0;      // $FILE_NAME "Real size": only rewritten by create/rename
    u64  dataSize    = 0;      // unnamed $DATA stream: the size the shell reports
    bool haveData    = false;
    std::vector<u64> extRefs;  // complete file references from $ATTRIBUTE_LIST
    bool attributeListValid = true;

    // Walks the attributes of one record (the base record, then any extension records).
    auto visit = [&](const u8* r) {
        u32 off = rd16(r + 0x14);
        while (off + 8 <= recordSize_) {
            const u32 type = rd32(r + off);
            if (type == ATTR_END) break;
            const u32 len = rd32(r + off + 4);
            if (len < 24 || len > recordSize_ - off) break;
            const u8 nonResident = r[off + 8];
            if (nonResident && len < 0x40) break;
            if (!nonResident && (rd16(r + off + 0x14) > len || rd32(r + off + 0x10) > len - rd16(r + off + 0x14))) break;

            if (type == ATTR_STANDARD_INFO && !nonResident) {
                // $STANDARD_INFORMATION: LastWriteTime at +0x08, FileAttributes at +0x20.
                const u16 valOff = rd16(r + off + 0x14);
                const u8* si = r + off + valOff;
                if (si + 0x10 <= r + off + len) out.mtime = rd64(si + 0x08);
                // Attributes live here (HIDDEN/SYSTEM/ARCHIVE/READONLY...). The directory bit
                // is NOT part of them - see the record-header flag below.
                if (si + 0x24 <= r + off + len) out.attrs = rd32(si + 0x20);
            } else if (type == ATTR_FILE_NAME && !nonResident) {
                const u16 valOff = rd16(r + off + 0x14);
                const u8* fn = r + off + valOff;
                if (valOff <= len && len - valOff >= 0x42 && rd32(r + off + 0x10) >= 0x42 &&
                    (u32)fn[0x40] * 2 <= rd32(r + off + 0x10) - 0x42) {
                    const u64 parentFrn = rd64(fn + 0x00);
                    const u32 fnAttrs   = rd32(fn + 0x38);
                    const u8  nameLen   = fn[0x40];
                    const u8  ns        = fn[0x41];
                    const wchar_t* namePtr = (const wchar_t*)(fn + 0x42);
                    if (sawNameAttribute) *sawNameAttribute = true;
                    // Used to classify a record that could not be indexed: only DOS aliases
                    // mean "nothing to show", a real name that failed is a different problem.
                    if (ns != 2) { if (sawNonDosName) *sawNonDosName = true; }
                    // Counted here so the caller does not have to walk the attributes again
                    // just to report hard links.
                    if (ns != 2) {
                        char linkBuf[MAX_NAME_UTF8];
                        const size_t linkBytes = fileNameToUtf8(namePtr, nameLen, linkBuf);
                        std::string linkName(linkBuf, linkBytes);
                        const auto duplicate = std::find_if(out.names.begin(), out.names.end(),
                            [&](const MftName& item) { return item.parentFrn == parentFrn && item.name == linkName; });
                        if (duplicate == out.names.end()) {
                            out.names.push_back({parentFrn, std::move(linkName)});
                            ++out.nameCount;
                        }
                    }

                    // Prefer Win32 / Win32&DOS names over POSIX (0) and skip the DOS 8.3 alias
                    // (2). Keep scanning instead of breaking: the unnamed $DATA that carries the
                    // real size comes after $FILE_NAME.
                    const bool better = (ns == 1 || ns == 3);
                    if (ns != 2 && (!haveName || (better && !nameIsWin32))) {
                        out.parentFrn = parentFrn;
                        if (out.attrs == 0) out.attrs = fnAttrs;    // fallback when no $SI
                        nameSize = rd64(fn + 0x30);
                        if (out.mtime == 0) out.mtime = rd64(fn + 0x18);   // $FILE_NAME time
                        // Bounded by MAX_NAME_UTF8: no sizing pass and no temporary string.
                        char         nameBuf[MAX_NAME_UTF8];
                        const size_t nameBytes = fileNameToUtf8(namePtr, nameLen, nameBuf);
                        out.name.assign(nameBuf, nameBytes);
                        haveName    = true;
                        nameIsWin32 = better;
                    }
                }
            } else if (type == ATTR_DATA && r[off + 9] == 0) {
                // The unnamed $DATA stream is the file content: its size is what the shell
                // shows. $FILE_NAME's "Real size" is only refreshed by create/rename, so a file
                // that grew after it was created still reports 0 there.
                if (off + (nonResident ? 0x38u : 0x14u) <= recordSize_ &&
                    (!nonResident || rd64(r + off + 0x10) == 0)) {
                    dataSize = nonResident ? rd64(r + off + 0x30) : (u64)rd32(r + off + 0x10);
                    haveData = true;
                }
            } else if (type == ATTR_ATTRIBUTE_LIST) {
                if (!nonResident) {
                    const u16 valueOff = rd16(r + off + 0x14);
                    const u32 valueLen = rd32(r + off + 0x10);
                    if (!collectAttributeReferences(r + off + valueOff, valueLen, extRefs))
                        attributeListValid = false;
                } else {
                    const u64 lowestVcn = rd64(r + off + 0x10);
                    const u64 valueLen = rd64(r + off + 0x30);
                    const u64 allocatedSize = rd64(r + off + 0x28);
                    std::vector<Extent> ex;
                    std::vector<std::pair<u64, u64>> runs;
                    if (lowestVcn != 0 || valueLen > allocatedSize ||
                        !decodeRunList(r + off, len, rd16(r + off + 0x20), 0, ex)) {
                        attributeListValid = false;
                    } else {
                        u64 covered = 0;
                        for (const auto& extent : ex) {
                            if (extent.vcn < 0 || (u64)extent.vcn != covered ||
                                extent.clusters > std::numeric_limits<u64>::max() - covered) {
                                attributeListValid = false; break;
                            }
                            covered += extent.clusters;
                            runs.emplace_back(extent.lcn, extent.clusters);
                        }
                        if (covered > std::numeric_limits<u64>::max() / clusterSize_) {
                            attributeListValid = false;
                        } else {
                            const u64 runCapacity = covered * clusterSize_;
                            if (valueLen > runCapacity || allocatedSize > runCapacity)
                                attributeListValid = false;
                        }
                        const auto readAligned = [this, physicalReader](u64 phys, u8* dst, size_t n) {
                            const size_t sector = bytesPerSector_;
                            const u64 aligned = phys / sector * sector;
                            const size_t prefix = (size_t)(phys - aligned);
                            if (n > std::numeric_limits<size_t>::max() - prefix - sector) return false;
                            const size_t total = (prefix + n + sector - 1) / sector * sector;
                            std::vector<u8> tmp(total);
                            const bool readOk = physicalReader
                                ? (*physicalReader)(aligned, tmp.data(), total)
                                : readAt(aligned, tmp.data(), total);
                            if (!readOk) return false;
                            std::memcpy(dst, tmp.data() + prefix, n);
                            return true;
                        };
                        const auto readLogical = [&](u64 offset, u8* dst, size_t n) {
                            return readNtfsStream(runs, clusterSize_, offset, dst, n, readAligned);
                        };
                        const auto visitEntry = [&extRefs](const u8* entry, u16) {
                            const u32 type = rd32(entry);
                            if (type == ATTR_FILE_NAME || type == ATTR_DATA)
                                extRefs.push_back(rd64(entry + 0x10));
                            return true;
                        };
                        if (attributeListValid &&
                            !walkAttributeListStream(valueLen, readLogical, visitEntry))
                            attributeListValid = false;
                    }
                }
            }
            off += len;
        }
    };

    visit(rec);
    if (!attributeListValid) { if (invalid) *invalid = true; return false; }

    // A directory large enough to need an $ATTRIBUTE_LIST keeps $FILE_NAME (and files can keep
    // $DATA) in extension records. Following the list is the only way to name such a record:
    // without it every big directory (C:\Windows\System32, browser cache dirs) was indexed as
    // nameless, which left its children pointing at a record that did not exist.
    if (!extRefs.empty()) {
        // One random device read per entry. A large, fragmented directory lists dozens to
        // hundreds of $INDEX_ALLOCATION/$BITMAP extensions that add nothing to the index, so
        // following stops as soon as the record can be named. An extension record that cannot
        // be read (or that belongs to another file by now) ends the walk as well: dropping the
        // row would silently lose the directory and orphan everything below it.
        constexpr size_t kMaxExtRecords = 512;
        std::vector<u64> visited;
        for (size_t i = 0; i < extRefs.size() && visited.size() < kMaxExtRecords; ++i) {
            const u64 ref = extRefs[i];
            const u64 number = ref & 0x0000FFFFFFFFFFFFull;
            if (number == recordNumber || std::find(visited.begin(), visited.end(), ref) != visited.end()) continue;
            if (haveName && (flags & 0x0002)) break;             // directory: its name is enough
            visited.push_back(ref);
            std::vector<u8> buf;
            const bool readOk = extensionReader
                ? (*extensionReader)(number, buf)
                : readRecordRaw(number, buf);
            if (!readOk || buf.size() != recordSize_ || std::memcmp(buf.data(), "FILE", 4) != 0 ||
                !validAttributes(buf.data(), recordSize_) ||
                rd16(buf.data() + 0x10) != (u16)(ref >> 48) ||
                rd64(buf.data() + 0x20) != out.frn) {
                if (extUnreadable) *extUnreadable = true;
                break;
            }
            visit(buf.data());
            if (!attributeListValid) { if (invalid) *invalid = true; return false; }
        }
    }

    // NTFS keeps FILE_ATTRIBUTE_DIRECTORY out of both $STANDARD_INFORMATION and $FILE_NAME;
    // it lives in the MFT record header (0x16 bit 0x0002). GetFileAttributes() and the USN
    // journal synthesize the bit at runtime, so the builder has to do the same - otherwise
    // every directory is indexed as a plain file (no folder icon, no drill-down).
    if (flags & 0x0002) out.attrs |= 0x0010u;          // FILE_ATTRIBUTE_DIRECTORY

    // Directories have no unnamed $DATA stream: their size stays 0, as in the shell.
    out.size = haveData ? dataSize : nameSize;
    return haveName;
}

u64 NtfsVolume::recordSlotCount() {
    if (!handle_.valid()) return 0;
    NTFS_VOLUME_DATA_BUFFER vd{};
    DWORD                    got = 0;
    if (!::DeviceIoControl(handle_.h, FSCTL_GET_NTFS_VOLUME_DATA, nullptr, 0, &vd, sizeof(vd), &got,
                           nullptr))
        return 0;
    if (vd.BytesPerFileRecordSegment == 0) return 0;
    return (u64)vd.MftValidDataLength.QuadPart / vd.BytesPerFileRecordSegment;
}

bool NtfsVolume::readMftStream(u64 offset, void* buf, size_t size) const {
    return readNtfsStream(mftRuns_, clusterSize_, offset, static_cast<u8*>(buf), size,
        [this](u64 phys, u8* dest, size_t length) {
            const u64 sector = bytesPerSector_;
            const u64 aligned = phys / sector * sector;
            const size_t prefix = (size_t)(phys - aligned);
            if (length > std::numeric_limits<size_t>::max() - prefix - (size_t)sector) return false;
            const size_t total = ((prefix + length + (size_t)sector - 1) / (size_t)sector) * (size_t)sector;
            if (!prefix && total == length) return readAt(aligned, dest, length);
            std::vector<u8> tmp(total);
            if (!readAt(aligned, tmp.data(), total)) return false;
            std::memcpy(dest, tmp.data() + prefix, length);
            return true;
        });
}

bool NtfsVolume::readRecordRaw(u64 recordNumber, std::vector<u8>& buf) const {
    if (recordNumber > std::numeric_limits<u64>::max() / recordSize_) return false;
    const u64 offset = recordNumber * (u64)recordSize_;
    if (offset > mftRealSize_ || recordSize_ > mftRealSize_ - offset) return false;
    buf.resize(recordSize_);
    if (!readMftStream(offset, buf.data(), buf.size()) || std::memcmp(buf.data(), "FILE", 4) != 0)
        return false;
    return applyFixup(buf.data()) && validAttributes(buf.data(), recordSize_);
}

bool NtfsVolume::readRecord(u64 recordNumber, MftEntry& out) {
    std::vector<u8> buf;
    if (!readRecordRaw(recordNumber, buf)) return false;
    return parseRecord(buf.data(), recordNumber, out);
}

bool NtfsVolume::refreshRecordMap(std::string& err) {
    std::vector<std::pair<u64, u64>> runs;
    u64 realSize = 0;
    if (!parseMftRuns(runs, realSize, err)) return false;
    mftRuns_ = std::move(runs);
    mftRealSize_ = realSize;
    return true;
}

NtfsVolume::RecordState NtfsVolume::readCurrentRecord(u64 recordNumber, MftEntry& out,
                                                        std::string& err) {
    if (mftRuns_.empty() || recordNumber > std::numeric_limits<u64>::max() / recordSize_) {
        err = "MFT record map unavailable or record number invalid";
        return RecordState::Error;
    }
    const u64 offset = recordNumber * (u64)recordSize_;
    if (offset >= mftRealSize_) return RecordState::Absent;
    if (recordSize_ > mftRealSize_ - offset) {
        err = "MFT record exceeds stream bounds"; return RecordState::Error;
    }
    std::vector<u8> buf(recordSize_);
    if (!readMftStream(offset, buf.data(), buf.size())) {
        err = "cannot read MFT record"; return RecordState::Error;
    }
    if (std::memcmp(buf.data(), "FILE", 4) != 0) {
        err = "invalid MFT record signature"; return RecordState::Error;
    }
    if (!(rd16(buf.data() + 0x16) & 1)) return RecordState::Absent;
    if (!applyFixup(buf.data()) || !validAttributes(buf.data(), recordSize_)) {
        err = "invalid live MFT record"; return RecordState::Error;
    }
    if (!parseRecord(buf.data(), recordNumber, out)) {
        err = "live MFT record cannot be resolved"; return RecordState::Error;
    }
    return RecordState::Present;
}

bool NtfsVolume::enumerate(const MftCallback& cb, std::string& err) {
    stats_ = {};
    std::vector<std::pair<u64, u64>> runs;
    if (!parseMftRuns(runs, mftRealSize_, err)) return false;
    mftRuns_ = runs;            // cached for the attribute-list follow and readRecord()

    // A bad sector (or a device that goes away mid-scan) must not throw away the whole volume:
    // unreadable windows and corrupt records are counted and skipped, and only a volume whose
    // scan could not read a single slot is reported as failed. The counts end up in stats(),
    // which the generation builder logs.
    const size_t chunkBytes = (8u << 20) / recordSize_ * recordSize_;
    std::vector<u8> buf(chunkBytes);
    std::vector<u8> single(recordSize_);
    MftEntry e;
    u64      unreadableSlots = 0;
    u64      unresolved      = 0;      // an unreadable attribute list hides the record's row
    int      unreadableWindows = 0;    // windows that needed the per-record fallback
    constexpr int    kMaxRecordFallbacks = 8;    // after that the rest is assumed unreadable
    constexpr size_t kUnreadableRunProbe = 16;   // probes before a run is called dead

    const auto handleRecord = [&](u8* rec, u64 recordNumber) {
        ++stats_.slots;
        if (std::memcmp(rec, "FILE", 4) != 0 || !(rd16(rec + 0x16) & 1)) return;
        if (!applyFixup(rec) || !validAttributes(rec, recordSize_)) {
            ++stats_.invalidRecords;
            return;
        }
        ++stats_.inUse;
        // Extension records carry the base-file reference at 0x20. Their attributes are
        // consumed while parsing that base record; treating each extension slot as a
        // skipped file inflated the old "other" count by tens of thousands on real disks.
        if (rd64(rec + 0x20) != 0) {
            ++stats_.extensionRecords;
            return;
        }
        bool invalid       = false;
        bool sawNameAttr   = false;
        bool sawNonDosName = false;
        bool extUnreadable = false;
        if (parseRecord(rec, recordNumber, e, &invalid, &sawNameAttr, &sawNonDosName, &extUnreadable)) {
            ++stats_.indexed;
            if (e.nameCount > 1) ++stats_.multiName;
            if (extUnreadable) ++stats_.partialRecords;
            cb(e);
            return;
        }
        if (invalid) {
            // The record exists but its own attribute list is malformed: it has no usable row,
            // and one such record must not stop the scan. (An unreadable extension record does
            // not land here - the row is kept with what the base record carried, see above.)
            ++unresolved;
            ++stats_.skipOther;
        } else if (!sawNameAttr) {
            ++stats_.skipNoName;
            if (stats_.noNameRecordNumbers.size() < 16)
                stats_.noNameRecordNumbers.push_back(recordNumber);
        } else if (!sawNonDosName) {
            ++stats_.skipDosOnly;
        } else {
            ++stats_.skipOther;
        }
    };

    for (u64 pos = 0; pos < mftRealSize_;) {
        const size_t want = (size_t)std::min<u64>(mftRealSize_ - pos, chunkBytes);
        const size_t count = want / recordSize_;
        // parseMftRuns() guarantees a whole number of records, so this only guards the loop
        // against a future change that relaxes it.
        if (!count) break;
        if (!readMftStream(pos, buf.data(), want)) {
            // Do not lose the readable records of this window: retry it one record at a time so
            // only the sectors that really fail are skipped. A window that is dead as a whole
            // is cheap to give up on (bounded probes), and after a few such windows the rest of
            // the volume is assumed unreadable instead of paying one device read per record.
            if (++unreadableWindows > kMaxRecordFallbacks) {
                stats_.slots += count;
                unreadableSlots += count;
                stats_.unreadableBytes += (u64)count * recordSize_;
                pos += (u64)count * recordSize_;
                continue;
            }
            size_t i = 0;
            while (i < count) {
                const u64 recPos = pos + (u64)i * recordSize_;
                if (readMftStream(recPos, single.data(), recordSize_)) {
                    handleRecord(single.data(), recPos / recordSize_);
                    ++i;
                    continue;
                }
                size_t run = 1;
                while (run < kUnreadableRunProbe && i + run < count &&
                       !readMftStream(pos + (u64)(i + run) * recordSize_, single.data(),
                                      recordSize_))
                    ++run;
                if (run == kUnreadableRunProbe) run = count - i;   // dead window: skip it whole
                stats_.slots += run;
                unreadableSlots += run;
                stats_.unreadableBytes += (u64)run * recordSize_;
                i += run;
            }
            pos += (u64)count * recordSize_;
            continue;
        }
        for (size_t i = 0; i < count; ++i)
            handleRecord(buf.data() + i * recordSize_, pos / recordSize_ + i);
        pos += (u64)count * recordSize_;
    }

    if (stats_.slots != 0 && unreadableSlots == stats_.slots) {
        err = "no MFT record of the volume could be read";
        return false;
    }
    if (stats_.unreadableBytes || stats_.invalidRecords || unresolved) {
        logMsg("$MFT: skipped %llu unreadable slot(s) (%llu byte(s)), %llu corrupt record(s) and"
               " %llu record(s) with a malformed attribute list\n",
               (unsigned long long)unreadableSlots, (unsigned long long)stats_.unreadableBytes,
               (unsigned long long)stats_.invalidRecords, (unsigned long long)unresolved);
    }
    if (stats_.partialRecords)
        logMsg("$MFT: %llu record(s) indexed without their full attribute list (extension"
               " record unreadable or reused)\n", (unsigned long long)stats_.partialRecords);
    return true;
}

} // namespace pti
