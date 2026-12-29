# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
"""Run as root with axis and the kernel driver. No addresses or routes."""
import errno
import re
import socket
import subprocess as sp
import sys
import tempfile
import time
from pathlib import Path

exe = sys.argv[1]
procs = []


def query(name):
    return sp.check_output([exe, "show", name], timeout=3).decode()


with tempfile.TemporaryDirectory() as tmp:
    keys = [Path(tmp, str(i)) for i in range(2)]
    pubs = [sp.check_output([exe, "genkey", k]).decode().strip() for k in keys]
    pair = Path(tmp, "pair")
    sp.check_call([exe, "pair", keys[0], str(keys[1])+".pub", pair])
    socks = [socket.socket(type=socket.SOCK_DGRAM) for k in keys]
    for s in socks:
        s.bind(("127.0.0.1", 0))
    ports = [s.getsockname()[1] for s in socks]
    names = []
    try:
        for i, key in enumerate(keys):
            cfg = Path(tmp, f"ax{Path(tmp).name[-6:]}{i}.conf")
            keytext,pin,record = sp.check_output([exe, "pq-import", key, str(keys[1-i])+".pub", pair], text=True).splitlines()
            assert keytext == pubs[1-i]
            cfg.write_text(f"""[Interface]
PQIdentity = {key.read_text().strip()}
ListenPort = {ports[i]}
Table = off
DataPath = {"kernel" if i else "userspace"}
[Peer]
PublicKey = {pubs[1-i]}
PQPeer = {pin}{record}
AllowedIPs = 192.0.2.1/32
Endpoint = 127.0.0.1:{ports[1-i]}
PersistentKeepalive = 1
""")
            cfg.chmod(0o600)
            socks[i].close()
            p = sp.Popen([exe, "-f", cfg], stderr=sp.PIPE, text=True)
            procs.append(p)
            for line in p.stderr:
                m = re.search(r"axis: (\w+).*peer\(s\)", line)
                if m:
                    names.append(m[1])
                    break
                print(line.strip())
            assert len(names) == i+1
        for i, name in enumerate(names):
            for _ in range(50):
                out = query(name)
                if "latest handshake" in out:
                    break
                time.sleep(.1)
            assert "latest handshake" in out and pubs[1-i] in out and str(ports[i]) in out, out
            path = Path("/var/run/axis", name+".sock")
            with socket.socket(socket.AF_UNIX) as idle:
                idle.connect(str(path))
                idle.sendall(b"get=")
                idle.settimeout(2)
                assert pubs[1-i] in query(name)
                time.sleep(.6)
                idle.sendall(b"1\n\nget=1\n\n")
                data = b""
                while data.count(b"errno=0\n\n") < 2:
                    part = idle.recv(4096)
                    assert part
                    data += part
                assert data.count(b"protocol_version=247\n") == 2
                assert b"private_key" not in data and b"preshared_key" not in data
                idle.sendall(b"set=1\n\n")
                assert idle.recv(100) == b"errno=%d\n\n" % errno.EOPNOTSUPP  # peers from a profile
            with socket.socket(socket.AF_UNIX) as stalled:
                stalled.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1024)
                stalled.settimeout(2)
                stalled.connect(str(path))
                try:
                    stalled.sendall(b"get=1\n\n" * 1024)
                except (BrokenPipeError, ConnectionResetError):
                    pass
                assert "transfer:" in query(name)
            with socket.socket(socket.AF_UNIX) as broken:
                broken.connect(str(path))
                broken.sendall(b"get=1\n\n")
            assert "transfer:" in query(name)
            with socket.socket(socket.AF_UNIX) as idle:
                idle.connect(str(path))
                time.sleep(.1)
                procs[i].terminate()
                assert procs[i].wait(timeout=3) == 0
            assert not path.exists()
            print(name, "PASS")
    finally:
        for p in procs:
            if p.poll() is None:
                p.terminate()
                try:
                    p.wait(timeout=2)
                except sp.TimeoutExpired:
                    p.kill()
                    p.wait()
