import mmap
import pathlib
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).parents[1] / 'tools'))
from prettytext_index import Volume, IndexError_, layout_hash

def make_index(path):
    data = bytearray(12288)
    data[:8] = b'EVCM1\0\0\0'
    struct.pack_into('<II', data, 8, 3, layout_hash())
    struct.pack_into('<6Q', data, 16, 1, 3, 12, 0, 8, 4096)
    struct.pack_into('<II', data, 64, 4096, 8192)
    struct.pack_into('<I', data, 80, 42)
    struct.pack_into('<I', data, 88, 2)
    data[92:94] = b'D:'
    struct.pack_into('<3Q', data, 128, 0, 8204, len(data))
    data[8192:8204] = b'.foldera.txt'
    def rec(i, frn, parent, off, length, attrs=0, nxt=0):
        pos=4096+i*44
        struct.pack_into('<Q', data, pos, frn)
        struct.pack_into('<HII', data, pos+22, length, parent, off)
        struct.pack_into('<HI', data, pos+38, attrs, nxt)
    rec(0, 5, 0, 0, 1)
    rec(1, 20, 0, 1, 6)
    rec(2, 21, 1, 7, 5)
    path.write_bytes(data)

class MappingTests(unittest.TestCase):
    def test_search_and_live_delete(self):
        with tempfile.TemporaryDirectory() as d:
            path=pathlib.Path(d)/'index.db'
            make_index(path)
            volume=Volume(path)
            try:
                self.assertEqual(volume.search('A.TXT', 5), [r'D:\folder\a.txt'])
                self.assertEqual(volume.search(r'folder\a', 5), [r'D:\folder\a.txt'])
                with path.open('r+b') as f:
                    f.seek(4096+2*44+38)
                    f.write(struct.pack('<H', 0x8000))
                self.assertEqual(volume.search('a.txt', 5), [])
            finally:
                volume.close()
    def test_bad_layout_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            path=pathlib.Path(d)/'index.db'
            make_index(path)
            with path.open('r+b') as f:
                f.seek(12)
                f.write(b'bad!')
            with self.assertRaises(IndexError_):
                Volume(path)

if __name__ == '__main__':
    unittest.main()
