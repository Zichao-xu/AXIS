import os
import socket
import sys
import tempfile
from pathlib import Path

if not __debug__:
    raise SystemExit("Run without -O")

sizes = [
    1,
    64,
    1347,
    1348,
    1349,
    1367,
    1368,
    1369,
    16 * 1368 - 1,
    16 * 1368,
    16 * 1368 + 1,
    65535,
    65536,
    65537,
    8388609,
]


def get(s, n):
    data = bytearray()
    while len(data) < n:
        part = s.recv(n - len(data))
        if not part:
            raise RuntimeError("short read")
        data.extend(part)
    return data


addr = (sys.argv[2], 24998)
with socket.socket(
    socket.AF_INET6 if ":" in addr[0] else socket.AF_INET, socket.SOCK_STREAM
) as sock:
    sock.settimeout(15)
    if sys.argv[1] == "server":
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind(addr)
        sock.listen()
        with sock.accept()[0] as conn:
            conn.settimeout(15)
            for n in sizes * 6:
                conn.sendall(get(conn, n))
    else:
        sock.connect(addr)
        mode = Path("/sys/module/axis/parameters/mode")
        try:
            for m in range(3):
                mode.write_text(str(m))
                for file in (False, True):
                    for n in sizes:
                        buf = os.urandom(n)
                        if file:
                            with tempfile.TemporaryFile() as f:
                                f.write(buf)
                                f.flush()
                                assert sock.sendfile(f) == n
                        else:
                            sock.sendall(buf)
                        assert buf == get(sock, n)
                    print("pass", addr[0], m, "sendfile" if file else "sendall", len(sizes))
        finally:
            mode.write_text("0")
