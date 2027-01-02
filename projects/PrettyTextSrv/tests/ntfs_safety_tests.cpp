#include "usn.h"
#include "mft.h"
#include "checkpoint.h"
#include "internal_file.h"
#include "ntfs_stream.h"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <vector>

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--volume") == 0) {
        if (std::strlen(argv[2]) != 2 || argv[2][1] != ':' ||
            !((argv[2][0] >= 'A' && argv[2][0] <= 'Z') ||
              (argv[2][0] >= 'a' && argv[2][0] <= 'z'))) {
            std::cerr << "usage: ntfs_safety_tests.exe --volume C:\n";
            return 2;
        }
        const wchar_t drive = (argv[2][0] >= 'a' && argv[2][0] <= 'z')
            ? (wchar_t)(argv[2][0] - 'a' + 'A') : (wchar_t)argv[2][0];
        std::wstring volumePath = L"\\\\.\\";
        volumePath.push_back(drive);
        volumePath += L":";
        pti::NtfsVolume volume;
        std::string err;
        if (!volume.open(volumePath, err)) { std::cerr << err << '\n'; return 1; }
        pti::u64 count = 0;
        if (!volume.enumerate([&](const pti::MftEntry&) { ++count; }, err)) {
            std::cerr << "enumeration failed: " << err << '\n'; return 1;
        }
        const auto& stats = volume.stats();
        std::cout << "indexed base records: " << count
                  << ", extension records: " << stats.extensionRecords
                  << ", unindexed base records: "
                  << (stats.inUse - stats.indexed - stats.extensionRecords)
                  << " (no name " << stats.skipNoName
                  << ", DOS only " << stats.skipDosOnly
                  << ", unresolved " << stats.skipOther
                  << ", corrupt " << stats.invalidRecords
                  << ", unreadable bytes " << stats.unreadableBytes << ")\n";
        if (!stats.noNameRecordNumbers.empty()) {
            std::cout << "no-name MFT slots:";
            for (const auto number : stats.noNameRecordNumbers) std::cout << ' ' << number;
            std::cout << '\n';
        }
        return count ? 0 : 1;
    }
    std::vector<pti::u8> disk(128);
    for (size_t i = 0; i < disk.size(); ++i) disk[i] = (pti::u8)i;
    std::vector<std::pair<pti::u64,pti::u64>> runs{{1, 2}, {8, 2}};
    auto read = [&](pti::u64 off, pti::u8* dst, size_t n) {
        if (off > disk.size() || n > disk.size() - off) return false;
        std::memcpy(dst, disk.data() + off, n); return true;
    };
    pti::u8 joined[12]{};
    if (!pti::readNtfsStream(runs, 8, 10, joined, sizeof(joined), read)) return 13;
    for (int i = 0; i < 6; ++i)
        if (joined[i] != 18 + i || joined[i+6] != 64 + i) return 14;
    if (pti::readNtfsStream(runs, 8, 30, joined, sizeof(joined), read)) return 15;
    const std::vector<pti::InternalFileId> ids{{7, (9ull << 48) | 123}};
    if (!pti::isInternalFile(7, (9ull << 48) | 123, ids) ||
        pti::isInternalFile(8, (9ull << 48) | 123, ids) ||
        pti::isInternalFile(7, (10ull << 48) | 123, ids)) return 17;
    pti::usn::JournalData journal{};
    journal.journalId = 10; journal.firstUsn = 100; journal.lowestValidUsn = 120; journal.nextUsn = 200;
    pti::UsnMark mark{};
    mark.generation = 42; mark.serial = 77; mark.journalId = 10; mark.usn = 150;
    if (!pti::validUsnMark(mark, 42, 77, journal)) return 8;
    mark.dirty = 1;
    if (pti::validUsnMark(mark, 42, 77, journal)) return 9;
    mark.dirty = 0;
    if (pti::validUsnMark(mark, 43, 77, journal) || pti::validUsnMark(mark, 42, 78, journal)) return 10;
    mark.usn = 119;
    if (pti::validUsnMark(mark, 42, 77, journal)) return 11;
    mark.usn = 150; journal.journalId = 11;
    if (pti::validUsnMark(mark, 42, 77, journal)) return 12;
    std::vector<pti::u8> list(32, 0);
    const pti::u32 fileNameType = 0x30;
    const pti::u16 entryLength = 32;
    const pti::u64 listRef = (7ull << 48) | 123;
    std::memcpy(list.data(), &fileNameType, 4);
    std::memcpy(list.data()+4, &entryLength, 2);
    std::memcpy(list.data()+16, &listRef, 8);
    std::vector<pti::u64> refs;
    if (!pti::NtfsVolume::testAttributeList(list.data(), list.size(), refs) ||
        refs.size() != 1 || refs[0] != listRef) return 19;
    refs.clear();
    if (pti::NtfsVolume::testAttributeList(list.data(), list.size()-1, refs)) return 20;
    pti::NtfsVolume testVolume;
    pti::MftEntry entry;
    std::string readError;
    if (testVolume.readCurrentRecord(1, entry, readError) != pti::NtfsVolume::RecordState::Error ||
        readError.empty()) return 16;
    std::vector<pti::u8> named(1024, 0);
    std::memcpy(named.data(), "FILE", 4);
    const pti::u16 attrOff = 56, liveFlag = 1;
    std::memcpy(named.data()+0x14, &attrOff, 2);
    std::memcpy(named.data()+0x16, &liveFlag, 2);
    auto addName = [&](size_t at, pti::u64 parent, wchar_t ch, pti::u8 ns) {
        const pti::u32 type = 0x30, len = 96, valueLen = 68;
        const pti::u16 valueOff = 24;
        std::memcpy(named.data()+at, &type, 4);
        std::memcpy(named.data()+at+4, &len, 4);
        std::memcpy(named.data()+at+16, &valueLen, 4);
        std::memcpy(named.data()+at+20, &valueOff, 2);
        std::memcpy(named.data()+at+24, &parent, 8);
        named[at+24+0x40] = 1; named[at+24+0x41] = ns;
        std::memcpy(named.data()+at+24+0x42, &ch, 2);
    };
    addName(56, 10, L'a', 1);
    addName(152, 20, L'b', 1);
    addName(248, 10, L'A', 2); // DOS alias is not another hard link
    const pti::u32 endMarker = 0xffffffff;
    std::memcpy(named.data()+344, &endMarker, 4);
    if (!testVolume.testParseRecord(named.data(), 99, entry, 1024) ||
        entry.names.size() != 2 || entry.names[0].parentFrn != 10 ||
        entry.names[0].name != "a" || entry.names[1].parentFrn != 20 ||
        entry.names[1].name != "b") return 21;
    std::vector<pti::u8> extension(1024, 0);
    std::memcpy(extension.data(), "FILE", 4);
    const pti::u16 inUse = 1;
    const pti::u64 baseReference = (1ull << 48) | 50;
    std::memcpy(extension.data() + 0x16, &inUse, sizeof(inUse));
    std::memcpy(extension.data() + 0x20, &baseReference, sizeof(baseReference));
    if (testVolume.testParseRecord(extension.data(), 80, entry, 1024)) return 18;

    // Exercise the full $ATTRIBUTE_LIST walk without a raw volume: the base record points
    // to an extension record, which contains both the name and unnamed data size.
    constexpr pti::u64 baseFrn = (1ull << 48) | 50;
    constexpr pti::u64 extensionFrn = (2ull << 48) | 70;
    auto makeList = [&](bool malformed) {
        std::vector<pti::u8> list(64, 0);
        const pti::u32 nameType = 0x30, dataType = 0x80;
        const pti::u16 entryLength = malformed ? 25 : 32;
        std::memcpy(list.data(), &nameType, 4);
        std::memcpy(list.data() + 4, &entryLength, 2);
        std::memcpy(list.data() + 16, &extensionFrn, 8);
        const pti::u16 secondLength = 32;
        std::memcpy(list.data() + 32, &dataType, 4);
        std::memcpy(list.data() + 36, &secondLength, 2);
        std::memcpy(list.data() + 48, &extensionFrn, 8);
        return list;
    };
    auto makeBase = [&](const std::vector<pti::u8>& list, bool nonResident,
                        pti::u64 listSize) {
        std::vector<pti::u8> base(1024, 0);
        std::memcpy(base.data(), "FILE", 4);
        const pti::u16 sequenceNumber = 1, used = 1, attrOffset = 56;
        std::memcpy(base.data() + 0x10, &sequenceNumber, 2);
        std::memcpy(base.data() + 0x14, &attrOffset, 2);
        std::memcpy(base.data() + 0x16, &used, 2);
        const pti::u32 attrType = 0x20;
        const pti::u32 attrLength = nonResident ? 80 : (pti::u32)(24 + list.size());
        std::memcpy(base.data() + 56, &attrType, 4);
        std::memcpy(base.data() + 60, &attrLength, 4);
        if (!nonResident) {
            const pti::u16 valueOffset = 24;
            const pti::u32 valueLength = (pti::u32)list.size();
            std::memcpy(base.data() + 56 + 16, &valueLength, 4);
            std::memcpy(base.data() + 56 + 20, &valueOffset, 2);
            std::memcpy(base.data() + 56 + valueOffset, list.data(), list.size());
            const pti::u32 end = 0xffffffff;
            std::memcpy(base.data() + 56 + attrLength, &end, 4);
            return base;
        }
        base[56 + 8] = 1;
        const pti::u16 attrId = 1, runOffset = 64;
        const pti::u64 lowestVcn = 0, highestVcn = 1, allocated = 8192;
        std::memcpy(base.data() + 56 + 14, &attrId, 2);
        std::memcpy(base.data() + 56 + 16, &lowestVcn, 8);
        std::memcpy(base.data() + 56 + 24, &highestVcn, 8);
        std::memcpy(base.data() + 56 + 32, &runOffset, 2);
        std::memcpy(base.data() + 56 + 40, &allocated, 8);
        std::memcpy(base.data() + 56 + 48, &listSize, 8);
        // Two discontiguous clusters: VCN 0 at LCN 10, VCN 1 at LCN 20.
        const pti::u8 pairs[] = {0x11, 1, 10, 0x11, 1, 10, 0};
        std::memcpy(base.data() + 56 + runOffset, pairs, sizeof(pairs));
        const pti::u32 end = 0xffffffff;
        std::memcpy(base.data() + 56 + attrLength, &end, 4);
        return base;
    };
    auto makeExtension = [&](pti::u16 sequenceNumber, pti::u64 parentFrn) {
        std::vector<pti::u8> ext(1024, 0);
        std::memcpy(ext.data(), "FILE", 4);
        const pti::u16 attrOffset = 56, usedFlag = 1;
        std::memcpy(ext.data() + 0x10, &sequenceNumber, 2);
        std::memcpy(ext.data() + 0x14, &attrOffset, 2);
        std::memcpy(ext.data() + 0x16, &usedFlag, 2);
        std::memcpy(ext.data() + 0x20, &parentFrn, 8);
        addName(56, 5, L'n', 1);
        // addName writes into the existing fixture, so copy the generated filename attribute.
        std::memcpy(ext.data() + 56, named.data() + 56, 96);
        const pti::u32 dataType = 0x80, dataLength = 152, dataValueLength = 123;
        const pti::u16 valueOffset = 24;
        const pti::u32 dataSize = 123;
        std::memcpy(ext.data() + 152, &dataType, 4);
        std::memcpy(ext.data() + 156, &dataLength, 4);
        std::memcpy(ext.data() + 152 + 16, &dataValueLength, 4);
        std::memcpy(ext.data() + 152 + 20, &valueOffset, 2);
        std::memcpy(ext.data() + 152 + valueOffset, &dataSize, 4);
        const pti::u32 end = 0xffffffff;
        std::memcpy(ext.data() + 304, &end, 4);
        return ext;
    };
    auto noPhysicalRead = [](pti::u64, void*, size_t) { return false; };
    auto runResidentAttributeList = [&](const std::vector<pti::u8>& list,
                                        pti::u16 extSequence, pti::u64 extParent,
                                        bool provideExtension) {
        auto base = makeBase(list, false, list.size());
        auto ext = makeExtension(extSequence, extParent);
        pti::NtfsVolume::TestRecordReader recordReader =
            [&](pti::u64 number, std::vector<pti::u8>& out) {
                if (!provideExtension || number != (extensionFrn & 0x0000ffffffffffffull)) return false;
                out = ext;
                return true;
            };
        pti::MftEntry parsed;
        return testVolume.testParseRecordWithReaders(base.data(), 50, parsed, 1024, 4096, 512,
            recordReader, noPhysicalRead) ? parsed : pti::MftEntry{};
    };
    auto residentList = makeList(false);
    const auto fromResident = runResidentAttributeList(residentList, 2, baseFrn, true);
    if (fromResident.name != "n" || fromResident.names.size() != 1 ||
        fromResident.size != 123) {
        std::cerr << "resident attribute-list fixture failed: name=" << fromResident.name
                  << " names=" << fromResident.names.size() << " size=" << fromResident.size << '\n';
        return 22;
    }
    if (!runResidentAttributeList(residentList, 3, baseFrn, true).name.empty()) return 23;
    if (!runResidentAttributeList(residentList, 2, baseFrn + 1, true).name.empty()) return 24;
    if (!runResidentAttributeList(residentList, 2, baseFrn, false).name.empty()) return 25;
    auto malformedList = makeList(true);
    if (!runResidentAttributeList(malformedList, 2, baseFrn, true).name.empty()) return 26;

    // The attribute-list value itself spans two non-contiguous runs. Parsing it must join
    // the stream before walking entries, including entries after the first physical run.
    constexpr size_t listEntrySize = 32, listEntryCount = 157;
    std::vector<pti::u8> fragmentedList(listEntrySize * listEntryCount, 0);
    for (size_t i = 0; i < listEntryCount; ++i) {
        const pti::u32 type = i == 0 ? 0x30 : (i == 1 ? 0x80 : 0x90);
        const pti::u16 length = listEntrySize;
        std::memcpy(fragmentedList.data() + i * listEntrySize, &type, 4);
        std::memcpy(fragmentedList.data() + i * listEntrySize + 4, &length, 2);
        if (i < 2) std::memcpy(fragmentedList.data() + i * listEntrySize + 16, &extensionFrn, 8);
    }
    std::vector<pti::u8> fakeDisk(22 * 4096, 0);
    std::memcpy(fakeDisk.data() + 10 * 4096, fragmentedList.data(), 4096);
    std::memcpy(fakeDisk.data() + 20 * 4096, fragmentedList.data() + 4096,
                fragmentedList.size() - 4096);
    pti::NtfsVolume::TestPhysicalReader physicalReader =
        [&](pti::u64 offset, void* dst, size_t size) {
            if (offset > fakeDisk.size() || size > fakeDisk.size() - (size_t)offset) return false;
            std::memcpy(dst, fakeDisk.data() + (size_t)offset, size);
            return true;
        };
    auto fragmentedBase = makeBase({}, true, fragmentedList.size());
    auto extensionWithName = makeExtension(2, baseFrn);
    pti::NtfsVolume::TestRecordReader extensionReader =
        [&](pti::u64 number, std::vector<pti::u8>& out) {
            if (number != (extensionFrn & 0x0000ffffffffffffull)) return false;
            out = extensionWithName;
            return true;
        };
    pti::MftEntry fragmentedEntry;
    if (!testVolume.testParseRecordWithReaders(fragmentedBase.data(), 50, fragmentedEntry,
            1024, 4096, 512, extensionReader, physicalReader) ||
        fragmentedEntry.name != "n" || fragmentedEntry.size != 123) return 27;

    // A valid list just over one MiB streams across two non-contiguous runs without allocating
    // a buffer the size of the list. Its first entries refer to the extension record.
    constexpr size_t largeListSize = (1u << 20) + 32;
    std::vector<pti::u8> largeList(largeListSize, 0);
    for (size_t pos = 0; pos < largeList.size(); pos += 32) {
        const pti::u32 type = pos == 0 ? 0x30 : (pos == 32 ? 0x80 : 0x90);
        const pti::u16 length = 32;
        std::memcpy(largeList.data() + pos, &type, 4);
        std::memcpy(largeList.data() + pos + 4, &length, 2);
        if (pos < 64) std::memcpy(largeList.data() + pos + 16, &extensionFrn, 8);
    }
    constexpr size_t firstRunClusters = 128, secondRunClusters = 129;
    std::vector<pti::u8> largeDisk(430 * 4096, 0);
    const size_t firstRunBytes = firstRunClusters * 4096;
    std::memcpy(largeDisk.data() + 10 * 4096, largeList.data(), firstRunBytes);
    std::memcpy(largeDisk.data() + 300 * 4096, largeList.data() + firstRunBytes,
                largeList.size() - firstRunBytes);
    pti::NtfsVolume::TestPhysicalReader largePhysicalReader =
        [&](pti::u64 offset, void* dst, size_t size) {
            if (offset > largeDisk.size() || size > largeDisk.size() - (size_t)offset) return false;
            std::memcpy(dst, largeDisk.data() + (size_t)offset, size);
            return true;
        };
    auto largeBase = makeBase({}, true, largeList.size());
    const pti::u64 largeAllocatedSize = (firstRunClusters + secondRunClusters) * 4096;
    const pti::u64 largeHighestVcn = firstRunClusters + secondRunClusters - 1;
    std::memcpy(largeBase.data() + 56 + 24, &largeHighestVcn, 8);
    std::memcpy(largeBase.data() + 56 + 40, &largeAllocatedSize, 8);
    const pti::u8 largeRunList[] = {0x11, 128, 10, 0x22, 129, 0, 0x22, 1, 0};
    std::memcpy(largeBase.data() + 56 + 64, largeRunList, sizeof(largeRunList));
    pti::MftEntry largeEntry;
    if (!testVolume.testParseRecordWithReaders(largeBase.data(), 50, largeEntry,
            1024, 4096, 512, extensionReader, largePhysicalReader) ||
        largeEntry.name != "n" || largeEntry.size != 123) return 28;

    // Declared logical size beyond the allocation or decoded run coverage is rejected.
    auto truncatedRunBase = makeBase({}, true, 9000);
    pti::MftEntry rejectedEntry;
    if (testVolume.testParseRecordWithReaders(truncatedRunBase.data(), 50, rejectedEntry,
            1024, 4096, 512, extensionReader, physicalReader)) return 29;

    // Bootstrap the $MFT stream itself from a base $DATA run and an extension $DATA run
    // discovered through the base record's resident $ATTRIBUTE_LIST.
    auto put16 = [](std::vector<pti::u8>& bytes, size_t offset, pti::u16 value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    };
    auto put32 = [](std::vector<pti::u8>& bytes, size_t offset, pti::u32 value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    };
    auto put64 = [](std::vector<pti::u8>& bytes, size_t offset, pti::u64 value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    };
    auto sealFileRecord = [&](std::vector<pti::u8>& bytes) {
        const pti::u16 usaOffset = 48, usaCount = 3, usn = 0xa55a;
        put16(bytes, 4, usaOffset);
        put16(bytes, 6, usaCount);
        put16(bytes, usaOffset, usn);
        put16(bytes, usaOffset + 2, 0x1234);
        put16(bytes, usaOffset + 4, 0x5678);
        put16(bytes, 510, usn);
        put16(bytes, 1022, usn);
    };
    auto makeMftBootstrapDisk = [&](pti::u16 extensionSequence,
                                    pti::u64 extensionBaseReference,
                                    bool nonResidentAttributeList = false,
                                    size_t attributeListSize = 32) {
        const size_t listClusters = (attributeListSize + 4095) / 4096;
        const size_t diskClusters = nonResidentAttributeList
            ? std::max<size_t>(8, 5 + listClusters) : 8;
        std::vector<pti::u8> disk(diskClusters * 4096, 0);
        std::vector<pti::u8> baseRecord(1024, 0);
        std::memcpy(baseRecord.data(), "FILE", 4);
        put16(baseRecord, 0x10, 1);
        put16(baseRecord, 0x14, 56);
        put16(baseRecord, 0x16, 1);
        // $DATA: VCN 0 -> LCN 1, with a logical size of two clusters.
        put32(baseRecord, 56, 0x80);
        put32(baseRecord, 60, 72);
        baseRecord[64] = 1;
        put16(baseRecord, 70, 7);
        put64(baseRecord, 72, 0);
        put64(baseRecord, 80, 0);
        put16(baseRecord, 88, 64);
        put64(baseRecord, 96, 4096);
        put64(baseRecord, 104, 8192);
        const pti::u8 firstRun[] = {0x11, 1, 1, 0};
        std::memcpy(baseRecord.data() + 56 + 64, firstRun, sizeof(firstRun));
        // Resident $ATTRIBUTE_LIST: the second $DATA extent is in MFT slot 3.
        const size_t listAttribute = 128;
        std::vector<pti::u8> listValue(attributeListSize, 0);
        for (size_t pos = 0; pos < listValue.size(); pos += 32) {
            put32(listValue, pos, pos == 0 ? 0x80 : 0x90);
            put16(listValue, pos + 4, 32);
        }
        put64(listValue, 8, 1);
        const pti::u64 extensionReference = (2ull << 48) | 3;
        put64(listValue, 16, extensionReference);
        put16(listValue, 24, 7);
        put32(baseRecord, listAttribute, 0x20);
        if (!nonResidentAttributeList) {
            put32(baseRecord, listAttribute + 4, 56);
            put32(baseRecord, listAttribute + 16, 32);
            put16(baseRecord, listAttribute + 20, 24);
            std::memcpy(baseRecord.data() + listAttribute + 24, listValue.data(), listValue.size());
            put32(baseRecord, listAttribute + 56, 0xffffffff);
        } else {
            put32(baseRecord, listAttribute + 4, 72);
            baseRecord[listAttribute + 8] = 1;
            put16(baseRecord, listAttribute + 14, 8);
            put64(baseRecord, listAttribute + 16, 0);
            put64(baseRecord, listAttribute + 24, listClusters - 1);
            put16(baseRecord, listAttribute + 32, 64);
            put64(baseRecord, listAttribute + 40, listClusters * 4096);
            put64(baseRecord, listAttribute + 48, listValue.size());
            put64(baseRecord, listAttribute + 56, listValue.size());
            if (listClusters <= 0xff) {
                const pti::u8 listRun[] = {0x11, (pti::u8)listClusters, 5, 0};
                std::memcpy(baseRecord.data() + listAttribute + 64, listRun, sizeof(listRun));
            } else {
                const pti::u8 listRun[] = {0x12, (pti::u8)listClusters,
                    (pti::u8)(listClusters >> 8), 5, 0};
                std::memcpy(baseRecord.data() + listAttribute + 64, listRun, sizeof(listRun));
            }
            put32(baseRecord, listAttribute + 72, 0xffffffff);
        }
        sealFileRecord(baseRecord);

        std::vector<pti::u8> extensionRecord(1024, 0);
        std::memcpy(extensionRecord.data(), "FILE", 4);
        put16(extensionRecord, 0x10, extensionSequence);
        put16(extensionRecord, 0x14, 56);
        put16(extensionRecord, 0x16, 1);
        put64(extensionRecord, 0x20, extensionBaseReference);
        // $DATA: VCN 1 -> LCN 3. The LCN delta is relative to this runlist.
        put32(extensionRecord, 56, 0x80);
        put32(extensionRecord, 60, 72);
        extensionRecord[64] = 1;
        put16(extensionRecord, 70, 7);
        put64(extensionRecord, 72, 1);
        put64(extensionRecord, 80, 1);
        put16(extensionRecord, 88, 64);
        put64(extensionRecord, 96, 4096);
        put64(extensionRecord, 104, 8192);
        const pti::u8 secondRun[] = {0x11, 1, 3, 0};
        std::memcpy(extensionRecord.data() + 56 + 64, secondRun, sizeof(secondRun));
        put32(extensionRecord, 128, 0xffffffff);
        sealFileRecord(extensionRecord);

        std::memcpy(disk.data() + 4096, baseRecord.data(), baseRecord.size());
        std::memcpy(disk.data() + 4096 + 3 * 1024,
                    extensionRecord.data(), extensionRecord.size());
        if (nonResidentAttributeList)
            std::memcpy(disk.data() + 5 * 4096, listValue.data(), listValue.size());
        return disk;
    };
    const pti::u64 mftBaseReference = (1ull << 48); // base record number is zero
    auto bootstrapDisk = makeMftBootstrapDisk(2, mftBaseReference);
    pti::NtfsVolume::TestPhysicalReader bootstrapReader =
        [&](pti::u64 offset, void* dst, size_t size) {
            if (offset > bootstrapDisk.size() || size > bootstrapDisk.size() - (size_t)offset) return false;
            std::memcpy(dst, bootstrapDisk.data() + (size_t)offset, size);
            return true;
        };
    std::vector<std::pair<pti::u64, pti::u64>> mftRuns;
    pti::u64 mftRealSize = 0;
    std::string mftError;
    if (!testVolume.testParseMftRuns(mftRuns, mftRealSize, mftError,
            1024, 4096, 512, 1, bootstrapReader) ||
        mftRealSize != 8192 || mftRuns.size() != 2 ||
        mftRuns[0] != std::make_pair<pti::u64, pti::u64>(1, 1) ||
        mftRuns[1] != std::make_pair<pti::u64, pti::u64>(3, 1)) {
        std::cerr << "MFT bootstrap fixture failed: " << mftError
                  << " size=" << mftRealSize << " runs=" << mftRuns.size();
        for (const auto& run : mftRuns) std::cerr << " [" << run.first << ',' << run.second << ']';
        std::cerr << '\n';
        return 30;
    }
    auto nonResidentMftListDisk = makeMftBootstrapDisk(2, mftBaseReference, true);
    pti::NtfsVolume::TestPhysicalReader nonResidentMftListReader =
        [&](pti::u64 offset, void* dst, size_t size) {
            if (offset > nonResidentMftListDisk.size() || size > nonResidentMftListDisk.size() - (size_t)offset) return false;
            std::memcpy(dst, nonResidentMftListDisk.data() + (size_t)offset, size);
            return true;
        };
    mftRuns.clear();
    mftError.clear();
    if (!testVolume.testParseMftRuns(mftRuns, mftRealSize, mftError,
            1024, 4096, 512, 1, nonResidentMftListReader) ||
        mftRealSize != 8192 || mftRuns.size() != 2 ||
        mftRuns[0] != std::make_pair<pti::u64, pti::u64>(1, 1) ||
        mftRuns[1] != std::make_pair<pti::u64, pti::u64>(3, 1)) return 32;
    auto largeMftListDisk = makeMftBootstrapDisk(2, mftBaseReference, true, largeListSize);
    pti::NtfsVolume::TestPhysicalReader largeMftListReader =
        [&](pti::u64 offset, void* dst, size_t size) {
            if (offset > largeMftListDisk.size() || size > largeMftListDisk.size() - (size_t)offset) return false;
            std::memcpy(dst, largeMftListDisk.data() + (size_t)offset, size);
            return true;
        };
    mftRuns.clear();
    mftError.clear();
    if (!testVolume.testParseMftRuns(mftRuns, mftRealSize, mftError,
            1024, 4096, 512, 1, largeMftListReader) ||
        mftRealSize != 8192 || mftRuns.size() != 2 ||
        mftRuns[0] != std::make_pair<pti::u64, pti::u64>(1, 1) ||
        mftRuns[1] != std::make_pair<pti::u64, pti::u64>(3, 1)) return 33;
    auto staleExtensionDisk = makeMftBootstrapDisk(3, mftBaseReference);
    pti::NtfsVolume::TestPhysicalReader staleExtensionReader =
        [&](pti::u64 offset, void* dst, size_t size) {
            if (offset > staleExtensionDisk.size() || size > staleExtensionDisk.size() - (size_t)offset) return false;
            std::memcpy(dst, staleExtensionDisk.data() + (size_t)offset, size);
            return true;
        };
    mftRuns.clear();
    mftError.clear();
    if (testVolume.testParseMftRuns(mftRuns, mftRealSize, mftError,
            1024, 4096, 512, 1, staleExtensionReader) || mftError.empty()) return 31;

    std::vector<pti::u8> record(1024, 0);
    const pti::u16 usaOff = 48, usaCount = 3, sequence = 0x1234, replacement = 0x5678;
    std::memcpy(record.data()+4, &usaOff, 2);
    std::memcpy(record.data()+6, &usaCount, 2);
    std::memcpy(record.data()+48, &sequence, 2);
    std::memcpy(record.data()+50, &replacement, 2);
    std::memcpy(record.data()+52, &replacement, 2);
    std::memcpy(record.data()+510, &sequence, 2);
    std::memcpy(record.data()+1022, &sequence, 2);
    auto bad = record;
    bad[1022] = 0;
    if (testVolume.testFixup(bad.data(), 1024, 512) || bad[510] != record[510]) return 5;
    bad = record;
    bad[4] = 0xff; bad[5] = 0xff;
    if (testVolume.testFixup(bad.data(), 1024, 512)) return 6;
    if (!testVolume.testFixup(record.data(), 1024, 512) || record[510] != 0x78) return 7;
    std::vector<pti::u8> data(72, 0);
    const pti::i64 position = 123;
    std::memcpy(data.data(), &position, 8);
    const pti::u64 reference = (0x1234ull << 48) | 42;
    std::memcpy(data.data()+16, &reference, 8);
    const pti::u32 length = 64;
    const pti::u16 major = 2, nameLen = 2, nameOffset = 60;
    std::memcpy(data.data()+8, &length, 4);
    std::memcpy(data.data()+12, &major, 2);
    std::memcpy(data.data()+8+56, &nameLen, 2);
    std::memcpy(data.data()+8+58, &nameOffset, 2);
    data[68] = 'x';
    std::vector<pti::usn::Change> out;
    pti::i64 next = -1;
    std::string err;
    if (!pti::usn::parseJournalBuffer(data.data(), data.size(), out, next, err) ||
        next != position || out.size() != 1 || out[0].name != "x" || out[0].frn != reference) return 1;
    data[12] = 3;
    next = -1;
    // Unknown journal versions (V3/V4) are skipped by record length instead of failing the
    // whole read, which would drop the checkpoint and rebuild the volume.
    if (!pti::usn::parseJournalBuffer(data.data(), data.size(), out, next, err) ||
        next != position || !out.empty()) return 2;
    data[12] = 2;
    data[64] = 7;
    if (pti::usn::parseJournalBuffer(data.data(), data.size(), out, next, err)) return 3;
    if (pti::usn::parseJournalBuffer(data.data(), 7, out, next, err)) return 4;
    std::cout << "USN buffer checks passed\n";
    return 0;
}
