"""PrettyTextSrv protocol v9 client for local integration tests (Windows)."""
from __future__ import annotations
import argparse
import csv
import subprocess
import threading
import time
import json
import os
import struct
import sys
from dataclasses import dataclass

MAGIC, VERSION, MAX_PAYLOAD = 0x314C4345, 9, 64 << 20
HEADER = struct.Struct('<IHHII')

class ProtocolError(Exception):
    pass

def frame(kind: int, request_id: int, payload: bytes = b'') -> bytes:
    if len(payload) > MAX_PAYLOAD:
        raise ValueError('payload too large')
    return HEADER.pack(MAGIC, VERSION, kind, request_id, len(payload)) + payload

class Reader:
    def __init__(self, data: bytes):
        self.data, self.pos = data, 0
    def take(self, fmt: str):
        s = struct.Struct('<' + fmt)
        if s.size > len(self.data) - self.pos:
            raise ProtocolError('truncated payload')
        result = s.unpack_from(self.data, self.pos)
        self.pos += s.size
        return result
    def string(self):
        n, = self.take('I')
        if n > len(self.data) - self.pos:
            raise ProtocolError('truncated string')
        value = self.data[self.pos:self.pos+n].decode('utf-8', errors='strict')
        self.pos += n
        return value
    def finish(self):
        if self.pos != len(self.data):
            raise ProtocolError('unexpected trailing payload')

def decode(kind: int, payload: bytes):
    r = Reader(payload)
    if kind == 2:
        version, state, volumes, records = r.take('IIIQ')
        result = dict(version=version, state=state, volumes=volumes, records=records)
    elif kind == 4:
        records, elapsed_ms = r.take('QI')
        result = dict(records=records, elapsed_ms=elapsed_ms)
    elif kind == 16:
        code, = r.take('I')
        result = dict(code=code, message=r.string())
    elif kind == 21:
        generation, = r.take('Q')
        result = dict(generation=generation)
    elif kind == 24:
        mask, = r.take('I')
        result = dict(resync_mask=mask)
    elif kind == 27:
        hold, = r.take('I')
        result = dict(hold_seconds=hold)
    elif kind == 25:
        version, volume, count = r.take('QII')
        if count > (len(payload) - r.pos) // 44:
            raise ProtocolError('invalid change count')
        changes = []
        for _ in range(count):
            frn, parent, usn, reason, attrs, rec_id, prev_id = r.take('QQqIIII')
            changes.append(dict(frn=frn, parent_frn=parent, usn=usn, reason=reason,
                                attrs=attrs, rec_id=rec_id, prev_rec_id=prev_id, name=r.string()))
        result = dict(update_version=version, volume=volume, changes=changes)
    else:
        raise ProtocolError(f'unknown message type {kind}')
    r.finish()
    return result

@dataclass
class Message:
    kind: int
    request_id: int
    payload: dict

class Client:
    def __init__(self, pipe: str):
        if not pipe.startswith('\\\\.\\pipe\\') or len(pipe) > 256:
            raise ValueError('expected a local named pipe path')
        self.pipe = pipe
        self.stream = None
        self.next_id = 1
        self.pending = []
    def __enter__(self):
        self.stream = open(self.pipe, 'r+b', buffering=0)
        return self
    def __exit__(self, *args):
        if self.stream:
            self.stream.close()
            self.stream = None
    def send(self, kind, payload=b''):
        req = self.next_id
        self.next_id = self.next_id % 0xffffffff + 1
        data = frame(kind, req, payload)
        while data:
            n = self.stream.write(data)
            if not n:
                raise EOFError('pipe closed while writing')
            data = data[n:]
        return req
    def _read_exact(self, size):
        chunks = bytearray()
        while len(chunks) < size:
            chunk = self.stream.read(size - len(chunks))
            if not chunk:
                raise EOFError('pipe closed')
            chunks.extend(chunk)
        return bytes(chunks)
    def receive(self):
        magic, ver, kind, req, size = HEADER.unpack(self._read_exact(HEADER.size))
        if magic != MAGIC or ver != VERSION or size > MAX_PAYLOAD:
            raise ProtocolError('invalid frame header')
        return Message(kind, req, decode(kind, self._read_exact(size)))
    def request(self, kind, expected, payload=b''):
        req = self.send(kind, payload)
        while True:
            msg = self.receive()
            if msg.request_id == req:
                if msg.kind == 16:
                    raise ProtocolError(f"server error {msg.payload['code']}: {msg.payload['message']}")
                if msg.kind != expected:
                    raise ProtocolError('unexpected response type')
                return msg.payload
            self.pending.append(msg)
    def hello(self, token=''):
        raw = token.encode('utf-8')
        path = os.path.abspath(sys.executable).encode('utf-16-le')
        payload = struct.pack('<III', VERSION, os.getpid(), len(raw)) + raw
        payload += struct.pack('<I', len(path)//2) + path
        return self.request(1, 2, payload)
    def state(self):
        return self.request(20, 21)
    def subscribe(self, volumes=()):
        if len(volumes) > 32:
            raise ValueError('at most 32 volumes')
        payload = struct.pack('<I', len(volumes))
        for serial, journal_id, update_version in volumes:
            payload += struct.pack('<IQq', serial, journal_id, update_version)
        return self.request(23, 24, payload)
    def foreground(self, active=True):
        self.send(26, struct.pack('<I', bool(active)))
    def next_event(self):
        return self.pending.pop(0) if self.pending else self.receive()

def default_pipe():
    result = subprocess.run(['whoami', '/user', '/fo', 'csv', '/nh'], check=True,
                            capture_output=True, text=True)
    row = next(csv.reader(result.stdout.splitlines()))
    if len(row) != 2 or not row[1].startswith('S-1-'):
        raise RuntimeError('cannot determine current Windows user SID')
    # A developer build that lives outside %LOCALAPPDATA%\PrettyText appends an instance
    # suffix (see ipc::instanceSuffix()); take the exact name from the service log or pass
    # --pipe.
    return '\\\\.\\pipe\\PrettyTextSrv.' + row[1]

def interactive(client, db_dir, hello, limit):
    from prettytext_index import open_volumes, IndexError_
    if hello['state'] != 1:
        print('服务正在建立索引，等待完成…', flush=True)
        while True:
            msg = client.next_event()
            if msg.kind == 4:
                break
    volumes = open_volumes(db_dir)
    try:
        versions = [(h['serial'], 0, h['update_version'])
                    for h in (v.header() for v in volumes)]
        answer = client.subscribe(versions)
        if answer['resync_mask']:
            print('订阅时检测到版本变化；每次搜索将读取映射中的最新状态。', flush=True)
        client.foreground(True)
        disconnected = threading.Event()
        stop = threading.Event()
        def receive_updates():
            # Peek before reading, so shutdown never waits on a blocking pipe read.
            import ctypes
            import msvcrt
            from ctypes import wintypes
            peek = ctypes.WinDLL('kernel32', use_last_error=True).PeekNamedPipe
            peek.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.DWORD,
                             ctypes.POINTER(wintypes.DWORD), ctypes.POINTER(wintypes.DWORD),
                             ctypes.POINTER(wintypes.DWORD)]
            peek.restype = wintypes.BOOL
            handle = msvcrt.get_osfhandle(client.stream.fileno())
            buffer = bytearray()
            try:
                while not stop.is_set():
                    while client.pending:
                        client.pending.pop(0)
                    available = wintypes.DWORD()
                    if not peek(handle, None, 0, None, ctypes.byref(available), None):
                        raise OSError(ctypes.get_last_error(), 'named pipe disconnected')
                    if available.value:
                        chunk = client.stream.read(min(available.value, 1 << 20))
                        if not chunk:
                            raise EOFError('pipe closed')
                        buffer.extend(chunk)
                        while len(buffer) >= HEADER.size:
                            magic, version, kind, request_id, size = HEADER.unpack_from(buffer)
                            if magic != MAGIC or version != VERSION or size > MAX_PAYLOAD:
                                raise ProtocolError('invalid frame header')
                            if len(buffer) < HEADER.size + size:
                                break
                            payload = bytes(buffer[HEADER.size:HEADER.size + size])
                            del buffer[:HEADER.size + size]
                            decode(kind, payload)
                    else:
                        stop.wait(0.1)
            except (OSError, EOFError, ProtocolError, UnicodeError, ValueError):
                disconnected.set()
        worker = threading.Thread(target=receive_updates, daemon=True)
        worker.start()
        print(f"已连接；映射 {len(volumes)} 个卷。输入关键词搜索，:quit 退出。", flush=True)
        while True:
            try:
                query = input('搜索> ').strip()
            except EOFError:
                break
            if query.lower() in (':quit', ':q', 'exit'):
                break
            if not query:
                continue
            if disconnected.is_set():
                print('连接已断开，索引可能过期；请重启客户端。')
                break
            remaining = limit
            for volume in volumes:
                # A writer may publish a new record while a scan is underway.
                for attempt in range(3):
                    try:
                        results = volume.search(query, remaining)
                        break
                    except IndexError_:
                        if attempt == 2:
                            raise
                        time.sleep(0.02)
                for path in results:
                    print(path)
                remaining -= len(results)
                if remaining <= 0:
                    break
            print(f"显示 {limit - remaining} 条" + (f"（上限 {limit} 条）" if remaining == 0 else ''))
    finally:
        if 'stop' in locals():
            stop.set()
            worker.join(timeout=2)
        for volume in volumes:
            volume.close()

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pipe', help=r'local pipe; defaults to current user SID')
    parser.add_argument('--db-dir', default=r'D:\ddd\PrettyTextSrv\build-sln\test-db', help='directory containing the service index files')
    parser.add_argument('--limit', type=int, default=100, help='maximum results per search (1-10000)')
    parser.add_argument('--token-file', help='UTF-8 token file; never print the token')
    parser.add_argument('command', nargs='?', default='search', choices=['state', 'watch', 'search'])
    args = parser.parse_args()
    if not 1 <= args.limit <= 10000:
        parser.error('--limit must be between 1 and 10000')
    token = ''
    if args.token_file:
        with open(args.token_file, encoding='utf-8') as f:
            token = f.read(129).strip()
        if len(token) > 128:
            parser.error('token file too long')
    with Client(args.pipe or default_pipe()) as client:
        hello = client.hello(token)
        if args.command == 'search':
            interactive(client, args.db_dir, hello, args.limit)
        else:
            print(json.dumps({'hello': hello}), flush=True)
            if args.command == 'state':
                print(json.dumps(client.state()), flush=True)
            else:
                print(json.dumps({'subscribe': client.subscribe()}), flush=True)
                while True:
                    msg = client.next_event()
                    print(json.dumps({'type': msg.kind, 'request_id': msg.request_id, 'payload': msg.payload}, ensure_ascii=False), flush=True)

if __name__ == '__main__':
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8', errors='backslashreplace')
    try:
        main()
    except KeyboardInterrupt:
        print('\n已退出。')
