"""Read-only EVCM1 mapped index access for PrettyTextSrv test clients."""
from __future__ import annotations
import mmap
import struct
from pathlib import Path

INVALID = 0xffffffff
RECORD_SIZE = 44
LAYOUT = (b'EVCM1|hdr=192|rec=44|ro=4096|count@24|arena@32|gen@16|epoch@40'
          b'|upd@128|committed@136|mapped@144'
          b'|frn:0,parentFrn:8,mtime:16,nameLen:22,parent:24,nameOff:28,size:32,attrs:38,nextVersion:40')

def layout_hash():
    value = 2166136261
    for byte in LAYOUT:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value

class IndexError_(ValueError):
    pass

class Volume:
    def __init__(self, path: Path):
        self.path = path
        self.file = path.open('rb')
        try:
            self.map = mmap.mmap(self.file.fileno(), 0, access=mmap.ACCESS_READ)
            self.header()
        except BaseException:
            if hasattr(self, 'map'):
                self.map.close()
            self.file.close()
            raise

    def close(self):
        self.map.close()
        self.file.close()

    def header(self):
        m = self.map
        if len(m) < 192 or m[:8] != b'EVCM1\0\0\0':
            raise IndexError_('invalid index header')
        version, layout = struct.unpack_from('<II', m, 8)
        generation, count, arena, epoch, capacity, name_capacity = struct.unpack_from('<6Q', m, 16)
        records_offset, names_offset = struct.unpack_from('<II', m, 64)
        serial, = struct.unpack_from('<I', m, 80)
        label_len, = struct.unpack_from('<I', m, 88)
        update, committed, mapped = struct.unpack_from('<3Q', m, 128)
        expected_names = (4096 + capacity * RECORD_SIZE + 4095) // 4096 * 4096
        if (version != 3 or layout != layout_hash() or records_offset != 4096 or
            names_offset != expected_names or count > capacity or arena > name_capacity or
            label_len > 36 or mapped != names_offset + name_capacity or mapped > len(m) or
            committed > mapped or committed < names_offset or
            records_offset + count * RECORD_SIZE > names_offset):
            raise IndexError_('invalid index layout or bounds')
        label = m[92:92+label_len].decode('utf-8', errors='strict')
        return dict(generation=generation, count=count, arena=arena, epoch=epoch,
                    names_offset=names_offset, serial=serial, label=label,
                    update_version=update, committed=committed)

    def record(self, idx, h):
        if idx >= h['count']:
            raise IndexError_('record id out of bounds')
        off = 4096 + idx * RECORD_SIZE
        frn, parent_frn = struct.unpack_from('<QQ', self.map, off)
        name_len, parent, name_off = struct.unpack_from('<HII', self.map, off + 22)
        attrs, next_version = struct.unpack_from('<HI', self.map, off + 38)
        if name_off + name_len > h['arena'] or h['names_offset'] + name_off + name_len > h['committed']:
            raise IndexError_('record name out of bounds')
        name = self.map[h['names_offset']+name_off:h['names_offset']+name_off+name_len].decode('utf-8', errors='strict')
        return frn, parent, name, attrs, next_version

    def resolve(self, idx, h):
        seen = set()
        while idx != INVALID:
            if idx in seen or len(seen) >= 512:
                raise IndexError_('invalid version chain')
            seen.add(idx)
            rec = self.record(idx, h)
            if not rec[4]:
                return idx, rec
            idx = rec[4]
        return None

    def full_path(self, idx, h):
        parts, seen = [], set()
        while idx != INVALID:
            resolved = self.resolve(idx, h)
            if resolved is None:
                return None
            idx, rec = resolved
            if idx in seen or len(seen) >= 512 or rec[3] & 0x8000:
                return None
            seen.add(idx)
            if rec[2] != '.':
                parts.append(rec[2])
            if rec[1] == idx:
                break
            if rec[1] == INVALID:
                if rec[2] != '.':
                    return None
                break
            idx = rec[1]
        return h['label'] + '\\' + '\\'.join(reversed(parts))

    def search(self, query, limit):
        h = self.header()
        terms = query.casefold().split()
        hits = []
        for idx in range(h['count']):
            rec = self.record(idx, h)
            frn, parent, name, attrs, next_version = rec
            if attrs & 0x8000 or next_version or not name:
                continue
            if (frn & 0xffffffffffff) <= 15 and name != '.':
                continue
            if parent == INVALID and name != '.':
                continue
            # A query containing a path separator matches full paths; other queries match names.
            path_query = any('\\' in term or '/' in term for term in terms)
            if not path_query and not all(term in name.casefold() for term in terms):
                continue
            path = self.full_path(idx, h)
            if path is None or (path_query and not all(term.replace('/', '\\') in path.casefold() for term in terms)):
                continue
            hits.append(path)
            if len(hits) >= limit:
                break
        return hits

def open_volumes(directory):
    paths = sorted(Path(directory).glob('prettytext_srv.*.db'))
    if not paths:
        raise IndexError_('no published index files found in database directory')
    volumes = []
    try:
        for path in paths:
            volumes.append(Volume(path))
        serials = [v.header()['serial'] for v in volumes]
        if len(serials) != len(set(serials)) or len(volumes) > 32:
            raise IndexError_('duplicate or too many volumes')
        return volumes
    except BaseException:
        for volume in volumes:
            volume.close()
        raise
