#!/usr/bin/env python3
"""Independent checker for the EVCM1 index generation file (scheme B, P1/P2).

Usage: python mmf_check.py <path-to-prettytext_srv.N.db> [--sample N]

It re-implements the header/record parsing from src/mmf/mmf_format.h and
verifies the 11 invariants of the spec, so a C++ bug cannot hide behind a matching
C++ reader.
"""
import struct
import sys
import zlib

HDR_FMT = "<8sIIQQQQQQIIIIIII36sQQQ40s"
HDR_SIZE = 192
REC_FMT = "<QQ6sHII6sHI"
REC_SIZE = 44
LAYOUT_TEXT = (
    b"EVCM1|hdr=192|rec=44|ro=4096|count@24|arena@32|gen@16|epoch@40"
    b"|upd@128|committed@136|mapped@144"
    b"|frn:0,parentFrn:8,mtime:16,nameLen:22,parent:24,nameOff:28,size:32,attrs:38,nextVersion:40"
)
TOMBSTONE = 0x8000
ATTR_DIRECTORY = 0x0010
INVALID_REC = 0xFFFFFFFF


def fnv1a32(data: bytes) -> int:
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def fail(msg, errors):
    errors.append(msg)


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    path = argv[1]
    sample = 0
    if "--sample" in argv:
        sample = int(argv[argv.index("--sample") + 1])

    errors = []
    use_mmap = "--mmap" in argv
    if use_mmap:
        import mmap as _mmap
        f = open(path, "rb")
        blob = _mmap.mmap(f.fileno(), 0, access=_mmap.ACCESS_READ)
        print("reader    : mmap(ACCESS_READ)  (P2 read path)")
    else:
        f = open(path, "rb")
        blob = f.read()
        print("reader    : read()")
    if len(blob) < HDR_SIZE:
        print("FAIL: file shorter than the header")
        return 1

    (magic, version, layout_hash, generation, count, arena_size, epoch,
     records_capacity, names_capacity, records_offset, names_offset,
     flags, crc32, serial, reserved0, label_len, label,
     update_version, committed_length, mapped_length, reserved1) = \
        struct.unpack_from(HDR_FMT, blob, 0)

    print(f"file      : {path} ({len(blob)} bytes)")
    print(f"magic     : {magic!r}  version={version}  layoutHash={layout_hash:#010x}")
    print(f"generation: {generation}  updateVersion={update_version}  epoch={epoch}")
    print(f"count     : {count} / capacity {records_capacity}")
    print(f"arena     : {arena_size} / capacity {names_capacity}")
    print(f"offsets   : records={records_offset} names={names_offset}")
    print(f"lengths   : committed={committed_length} mapped={mapped_length}  flags={flags:#x}")
    print(f"volume    : serial={serial:#x} label={label[:label_len].decode('utf-8', 'replace')!r}")

    # 1. identity / layout
    if magic != b"EVCM1\x00\x00\x00":
        fail("magic mismatch", errors)
    if version != 1:
        fail(f"version {version} != 1", errors)
    if layout_hash != fnv1a32(LAYOUT_TEXT):
        fail(f"layoutHash {layout_hash:#x} != {fnv1a32(LAYOUT_TEXT):#x}", errors)
    if records_offset != 4096:
        fail(f"recordsOffset {records_offset} != 4096", errors)
    expect_names = (records_offset + records_capacity * REC_SIZE + 4095) // 4096 * 4096
    if names_offset != expect_names:
        fail(f"namesOffset {names_offset} != {expect_names}", errors)
    if mapped_length != len(blob):
        fail(f"mappedLength {mapped_length} != file size {len(blob)}", errors)

    # 9. committed length chain
    if committed_length != names_offset + arena_size:
        fail(f"committedLength {committed_length} != namesOffset+arenaSize", errors)
    if committed_length > mapped_length:
        fail("committedLength beyond mappedLength", errors)
    if count > records_capacity:
        fail(f"count {count} > recordsCapacity {records_capacity}", errors)
    if arena_size > names_capacity:
        fail(f"arenaSize {arena_size} > namesCapacity {names_capacity}", errors)

    # 3/4. per-record checks
    live = tomb = 0
    changed = 0
    dirs = 0
    sized = 0
    parents = 0
    records = []
    for rec_id in range(count):
        off = records_offset + rec_id * REC_SIZE
        frn, parent_frn, mtime, name_len, parent, name_off, size, attrs, next_ver = \
            struct.unpack_from(REC_FMT, blob, off)
        records.append((frn, parent, name_off, name_len, attrs, next_ver))
        if attrs & TOMBSTONE:
            tomb += 1
        else:
            live += 1
            if attrs & ATTR_DIRECTORY:
                dirs += 1
            if int.from_bytes(size, "little"):
                sized += 1
        if name_off + name_len > arena_size:
            fail(f"rec {rec_id}: name out of arena", errors)
        if parent not in (INVALID_REC,) and parent >= count:
            fail(f"rec {rec_id}: parent {parent} out of range", errors)
        if next_ver != 0:
            changed += 1
            if next_ver >= count:
                fail(f"rec {rec_id}: nextVersion {next_ver} out of range", errors)

    # 5. version chains terminate, bounded, never cycle
    for rec_id in range(count):
        cur, hops = rec_id, 0
        while True:
            nv = records[cur][5]
            if nv == 0:
                break
            hops += 1
            if hops > 64:
                fail(f"rec {rec_id}: version chain longer than 64", errors)
                break
            if nv >= count:
                break
            cur = nv

    # 5b. full path resolution on a sample (root '.' segment must be dropped)
    def resolve_live(rid):
        if rid == INVALID_REC or rid >= count:
            return None
        for _ in range(64):
            nv = records[rid][5]
            if nv == 0:
                return rid
            if nv >= count:
                return None
            rid = nv
        return None

    def full_path(rid):
        cur = resolve_live(rid)
        segs = []
        for _ in range(64):
            if cur is None:
                return None
            frn, parent, name_off, name_len, attrs, _nv = records[cur]
            nm = blob[names_offset + name_off: names_offset + name_off + name_len]
            if name_len and nm != b".":
                segs.append(nm.decode("utf-8", "replace"))
            if parent == INVALID_REC:
                break
            p = resolve_live(parent)
            if p is None or p == cur:
                break
            cur = p
        return "\\".join(reversed(segs))

    limit = count if sample <= 0 else min(sample, count)
    for rec_id in range(limit):
        if records[rec_id][0] and full_path(rec_id) is None:
            fail(f"rec {rec_id}: path cannot be resolved", errors)

    # 12. crc32 when the generation is sealed (spec 9: computed at seal time only)
    if flags & 0x2:
        want = crc32
        # two ranges only: the page padding between records and names is excluded
        got = zlib.crc32(blob[records_offset: records_offset + count * REC_SIZE])
        got = zlib.crc32(blob[names_offset: names_offset + arena_size], got) & 0xFFFFFFFF
        if got != want:
            fail(f"crc32 {got:#x} != header {want:#x}", errors)
        else:
            print(f"crc       : 0x{want:08x} (matches)")

    # A real volume has directories, and files carry a size. Zero of either means the
    # builder read the wrong MFT field for the whole class (see mft.cpp: $STANDARD_INFORMATION
    # for attributes, the unnamed $DATA stream for the size).
    if count > 1000 and dirs == 0:
        fail("no live record carries FILE_ATTRIBUTE_DIRECTORY", errors)
    if count > 1000 and sized == 0:
        fail("no live record has a non-zero size", errors)

    print(f"records   : live={live} tombstone={tomb} versioned={changed} dirs={dirs} sized={sized}")
    print(f"paths     : resolved {limit} record(s)")

    if errors:
        print(f"\nFAIL ({len(errors)} problem(s))")
        for e in errors[:20]:
            print("  -", e)
        return 1
    print("\nPASS: all invariants hold")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
