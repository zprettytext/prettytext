import importlib.util
import pathlib
import struct
import sys
import unittest

spec = importlib.util.spec_from_file_location('prettytext_client', pathlib.Path(__file__).parents[1] / 'tools' / 'prettytext_client.py')
client = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = client
spec.loader.exec_module(client)

class ProtocolTests(unittest.TestCase):
    def test_hello_and_frame(self):
        self.assertEqual(client.decode(2, struct.pack('<IIIQ', 8, 1, 2, 123))['records'], 123)
        self.assertEqual(client.HEADER.unpack(client.frame(20, 7)[:16]), (client.MAGIC, client.VERSION, 20, 7, 0))
    def test_batch_and_truncation(self):
        payload = struct.pack('<QIIQQqIIIII', 5, 42, 1, 10, 11, 12, 13, 14, 15, 16, 3) + b'abc'
        self.assertEqual(client.decode(25, payload)['changes'][0]['name'], 'abc')
        with self.assertRaises(client.ProtocolError):
            client.decode(25, payload[:-1])
        with self.assertRaises(client.ProtocolError):
            client.decode(25, struct.pack('<QII', 0, 0, 100))
    def test_extra_bytes_rejected(self):
        with self.assertRaises(client.ProtocolError):
            client.decode(21, b'\0' * 9)

if __name__ == '__main__':
    unittest.main()
