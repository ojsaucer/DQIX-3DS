#!/usr/bin/env python3
"""Record the real machine's IPC handshake through the melonDS oracle.

`func_020ce270` waits on `IsIPCCommandHandlerRegistered(8, 1)`, which tests
bit 8 of the ARM9 DTCM word at `0x027FFF88`. This probe walks vblank counts and
prints the main-RAM guard at `0x021117EC`, the FIFO/sync/IRQ counters, so the
handshake's real time and order are recorded instead of guessed.

Usage:

    tools/m2/oracle_ipc_probe.py --port 19871
    tools/m2/oracle_ipc_probe.py --port 19871 --counts 1,9,18,30,60

Start the server first (it owns the ROM path):

    tools/m2/oracle_server.py --backend melonds --port 19871 \\
        --oracle-exe build/tmp/nds_oracle.exe \\
        --rom "roms/... (USA) (En,Fr,Es).nds" --bios7 roms/bios7.bin
"""

import argparse
import json
import socket
import sys

GUARD = 0x021117EC


def call(sock, request):
    sock.sendall((json.dumps(request) + "\n").encode())
    buf = b""
    while not buf.endswith(b"\n"):
        chunk = sock.recv(65536)
        if not chunk:
            raise SystemExit("oracle closed the connection")
        buf += chunk
    return json.loads(buf)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=19871)
    parser.add_argument("--counts", default="1,3,6,9,12,18,30,60",
                        help="comma-separated vblank9 counts to stop at")
    args = parser.parse_args(argv)

    counts = [int(c) for c in args.counts.split(",") if c.strip()]
    sock = socket.create_connection((args.host, args.port), timeout=180)
    identity = call(sock, {"cmd": "identity"})
    if identity.get("backend") != "melonds":
        raise SystemExit("refused: this probe needs the melonds backend, got %r"
                         % identity.get("backend"))
    print("oracle: %s %s" % (identity["backend"], identity["build"][:12]))
    call(sock, {"cmd": "reset"})
    for target in counts:
        call(sock, {"cmd": "run_to_event", "event": "vblank9", "count": target})
        mem = call(sock, {"cmd": "read_mem", "region": "mainram",
                          "addr": GUARD, "length": 2})
        c = call(sock, {"cmd": "event_counts"})["counts"]
        print("vblank9 %5d guard=%s fifo9to7=%d fifo7to9=%d ipcsync_w=%d "
              "irq9=%d"
              % (target, mem.get("bytes"), c["fifo9to7"], c["fifo7to9"],
                 c["ipcsync_w"], c["irq9"]))
    call(sock, {"cmd": "close"})
    return 0


if __name__ == "__main__":
    sys.exit(main())
