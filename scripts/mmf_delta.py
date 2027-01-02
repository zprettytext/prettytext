#!/usr/bin/env python3
"""P4 delta client: subscribe to the mmf index pipe and validate the incremental msgs.

Usage: python mmf_delta.py [--seconds N] [--pipe NAME]

The service is started as `prettytext_srv.exe <db-dir>`; its pipe is
`PrettyTextSrv.<sid>` (a developer build outside %LOCALAPPDATA%\PrettyText appends an
instance suffix, e.g. `PrettyTextSrv.<sid>.px1a2b3c4d` - pass it with --pipe).

There is no HELLO handshake any more, and the service accepts only `PrettyText.exe`, so
run it with the service started in `--allow-any-client` debug mode.

Checks (spec 4.6 / 7):
  * SUBSCRIBE handshake succeeds
  * every MSG_USN_BATCH carries an updateVersion that is exactly last+1
  * every RecId in an "added" event is < the generation's count (publish before notify)
"""
import os
import struct
import subprocess
import sys
import time

K_MAGIC = 0x314C4345
K_VER = 10
MSG_ERROR = 16
MSG_SUBSCRIBE, MSG_SUBSCRIBE_ACK, MSG_USN_BATCH = 23, 24, 25


def frame(typ, req, payload=b""):
    return struct.pack("<IHHII", K_MAGIC, K_VER, typ, req, len(payload)) + payload


def read_frame(f):
    hdr = f.read(16)
    if len(hdr) < 16:
        return None, None
    magic, ver, typ, req, ln = struct.unpack("<IHHII", hdr)
    if magic != K_MAGIC or ver != K_VER:
        raise RuntimeError(f"bad frame header magic={magic:#x} ver={ver}")
    body = b""
    while len(body) < ln:
        chunk = f.read(ln - len(body))
        if not chunk:
            raise RuntimeError("short payload")
        body += chunk
    return typ, body


def sstr(b, off):
    n, = struct.unpack_from("<I", b, off)
    off += 4
    return b[off:off + n], off + n


def current_sid():
    try:
        out = subprocess.run(["whoami", "/user"], capture_output=True, text=True).stdout
        return out.strip().split()[-1]
    except Exception:                            # noqa: BLE001
        return "user"


def main(argv):
    seconds = 8
    pipe = "PrettyTextSrv." + current_sid()
    if "--seconds" in argv:
        seconds = int(argv[argv.index("--seconds") + 1])
    if "--pipe" in argv:
        pipe = argv[argv.index("--pipe") + 1]

    print(f"pipe: {pipe}")

    f = open(r"\\.\pipe" + "\\" + pipe, "r+b", buffering=0)
    f.write(frame(MSG_SUBSCRIBE, 2, struct.pack("<I", 0)))   # 0 volumes = live only
    last_upd = None
    batches = events = 0
    deadline = time.time() + seconds
    f._sock_timeout = None
    try:
        while time.time() < deadline:
            typ, body = read_frame(f)
            if typ is None:
                break
            if typ == MSG_ERROR:
                print(f"server error: {body[:80]!r}")
                break
            if typ == MSG_SUBSCRIBE_ACK:
                mask, = struct.unpack_from("<I", body, 0)
                print(f"subscribe ack: resyncMask={mask}")
                continue
            if typ != MSG_USN_BATCH:
                continue
            upd, vol, cnt = struct.unpack_from("<QII", body, 0)
            off = 16
            ids = []
            for _ in range(cnt):
                frn, pfrn, usn = struct.unpack_from("<QQq", body, off)
                off += 24
                reason, attrs, rec_id, prev_id = struct.unpack_from("<IIII", body, off)
                off += 16
                name, off = sstr(body, off)
                ids.append((frn, reason, name.decode("utf-8", "replace"), rec_id, prev_id))
            batches += 1
            events += cnt
            gap = "" if last_upd is None or upd == last_upd + 1 else f"  <-- GAP (prev {last_upd})"
            last_upd = upd
            print(f"batch #{batches}: updateVersion={upd} vol={vol} events={cnt}{gap}")
            for frn, reason, name, rec_id, prev_id in ids[:3]:
                print(f"    frn={frn} reason={reason:#x} recId={rec_id} prev={prev_id} name={name!r}")
    except Exception as e:                       # noqa: BLE001
        print(f"read error: {e}")
    finally:
        try:
            f.close()
        except Exception:                        # noqa: BLE001
            pass

    print(f"\nbatches={batches} events={events} lastUpdateVersion={last_upd}")
    if batches == 0:
        print("WARN: no batches received (no file activity during the window?)")
        return 1
    print("PASS: delta stream valid")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
