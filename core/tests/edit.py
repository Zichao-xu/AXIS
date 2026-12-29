# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
"""Live peers over the UAPI: python3 edit.py AXIS_TUN. Root on Linux, in disposable network namespaces.

One engine per namespace, each held by this script the way a controller holds it. AXIS_PATH=kernel
runs both ends on the kernel driver, the default is userspace.
"""
import errno
import os
import re
import secrets
import socket
import subprocess as sp
import sys
import tempfile
import threading
import time

if not __debug__:
    raise SystemExit("Assertions required")
exe = os.path.abspath(sys.argv[1])
path = {"kernel": "kernel", None: "userspace configured"}[os.environ.get("AXIS_PATH")]
tag = f"ed{os.getpid() % 10000}"
names = [f"{tag}-{i}" for i in range(3)]


def ip(*args):
    sp.check_call(["ip", *args])


class Engine:
    def __init__(self, i):
        self.ns, self.i, self.key = names[i], i, secrets.token_hex(32)
        # Every namespace gets its own /var/run/axis.
        self.p = sp.Popen(["ip", "netns", "exec", self.ns, "sh", "-c",
                           f"mount -t tmpfs none /var/run && exec {exe} -f -"], stdin=sp.PIPE, stderr=sp.PIPE, text=True)
        self.p.stdin.write(f"[Interface]\nPrivateKey = {self.key}\nAddress = 10.9.0.{i + 1}/24, fd09::{i + 1}/64\nListenPort = 4000\n"
                           f"Table = off\nDataPath = {path}\n\n")
        self.p.stdin.flush()
        for line in self.p.stderr:
            m = re.search(r"axis: (\w+)(?:, | on the ).*peer\(s\)", line)
            if m:
                break
        else:
            raise SystemExit("engine did not start")
        self.log = []
        threading.Thread(target=lambda: self.log.extend(self.p.stderr), daemon=True).start()
        self.sock = f"/proc/{self.p.pid}/root/run/axis/{m[1]}.sock"
        self.pub = re.search("local_public_key=(.*)", self.ask("get=1\n\n"))[1]

    def ask(self, text):
        with socket.socket(socket.AF_UNIX) as s:
            s.settimeout(5)
            s.connect(self.sock)
            s.sendall(text.encode())
            data = b""
            while not data.endswith(b"\n\n"):
                part = s.recv(65536)
                assert part, data
                data += part
        return data.decode()

    def set(self, *lines, want=0):
        got = int(self.ask("\n".join(("set=1",) + lines) + "\n\n").strip().split("=")[1])
        assert got == want, (lines, got, want)

    def add(self, other, psk):  # the third engine is reached over IPv6
        host = f"[2001:db8::{other.i + 1}]" if 2 in (self.i, other.i) else f"192.0.2.{other.i + 1}"
        self.set(f"public_key={other.pub}", f"preshared_key={psk}", f"endpoint={host}:4000",
                 f"allowed_ip=10.9.0.{other.i + 1}/32", f"allowed_ip=fd09::{other.i + 1}/128")

    def ping(self, i, ok=True, count=3):
        if ok:  # the first packet to a new peer only starts the handshake
            sp.run(["ip", "netns", "exec", self.ns, "ping", "-c", "1", "-W", "1", f"10.9.0.{i + 1}"], stdout=sp.DEVNULL)
        for host in (f"10.9.0.{i + 1}", f"fd09::{i + 1}"):
            r = sp.run(["ip", "netns", "exec", self.ns, "ping", "-c", str(count), "-i", ".1", "-W", "1", host],
                       capture_output=True, text=True)
            assert (" 0% packet loss" in r.stdout) == ok if ok else r.returncode, r.stdout


def background_flow(a, b, seconds):
    server = sp.Popen(["ip", "netns", "exec", b.ns, sys.executable, "-c",
                       "import socket;s=socket.create_server(('10.9.0.%d',5000));c=s.accept()[0];n=0\n"
                       "while d:=c.recv(1<<20): n+=len(d)\nprint(n)" % (b.i + 1)], stdout=sp.PIPE, text=True)
    time.sleep(.3)
    client = sp.Popen(["ip", "netns", "exec", a.ns, sys.executable, "-c",
                       "import socket,time;c=socket.create_connection(('10.9.0.%d',5000),5);t=time.time()+%d\n"
                       "while time.time()<t: c.sendall(bytes(1<<18))" % (b.i + 1, seconds)])
    return client, server


engines = []
try:
    ip("link", "add", tag, "type", "bridge")
    ip("link", "set", tag, "up")
    for i, n in enumerate(names):
        ip("netns", "add", n)
        ip("link", "add", f"{tag}v{i}", "type", "veth", "peer", "name", "e0", "netns", n)
        ip("link", "set", f"{tag}v{i}", "master", tag, "up")
        ip("-n", n, "addr", "add", f"192.0.2.{i + 1}/24", "dev", "e0")
        ip("-n", n, "addr", "add", f"2001:db8::{i + 1}/64", "dev", "e0", "nodad")
        ip("-n", n, "link", "set", "e0", "up")
        ip("-n", n, "link", "set", "lo", "up")
        engines.append(Engine(i))
    a, b, c = engines
    ab, ac = secrets.token_hex(32), secrets.token_hex(32)
    assert "public_key" not in a.ask("get=1\n\n").replace("local_public_key", "")

    pk = f"public_key={b.pub}"
    for lines in ((), ("remove=true",), (pk,), (pk, "allowed_ip=10.9.0.2/32"), (pk, "preshared_key=" + "0" * 64, "allowed_ip=10.9.0.2/32"),
                  (pk, f"preshared_key={ab}"), (pk, f"preshared_key={ab}", "allowed_ip=10.9.0.2"), (pk, f"preshared_key={ab}", "allowed_ip=0.0.0.0/0"), (pk, f"preshared_key={ab}", "allowed_ip=::/0"),
                  (pk, f"preshared_key={ab}", "endpoint=localhost:4000", "allowed_ip=10.9.0.2/32"),
                  (pk, f"preshared_key={ab}", "endpoint=192.0.2.2:0", "allowed_ip=10.9.0.2/32"),
                  (pk, f"preshared_key={ab}", *(f"allowed_ip=10.8.{i}.0/24" for i in range(17))),
                  (f"public_key={a.pub}", f"preshared_key={ab}", "allowed_ip=10.9.0.2/32"),
                  (pk, pk), (pk, "remove=false"), (pk, "listen_port=1")):
        a.set(*lines, want=errno.EINVAL)
    assert a.ask("get=2\n\n") == a.ask("set=1\npublic_key\n\n") == f"errno={errno.EINVAL}\n\n"
    assert "public_key" not in a.ask("get=1\n\n").replace("local_public_key", "")
    print("Refused requests change nothing")

    a.add(b, ab), b.add(a, ab)
    a.ping(1)
    a.set(f"public_key={c.pub}", f"preshared_key={ab}", "allowed_ip=10.9.0.3/32", want=errno.EINVAL)  # a pair key serves one pair
    a.set(f"public_key={c.pub}", f"preshared_key={ac}", "allowed_ip=10.9.0.0/30", want=errno.EEXIST)
    a.add(c, ac), c.add(a, ac)
    a.ping(2), a.ping(1)
    print("Add: traffic with both peers")

    # New prefixes keep the session: no loss under a steady ping, the handshake time unchanged.
    seen = lambda e: re.findall(r"last_handshake_time_n?sec=\d+", e.ask("get=1\n\n"))
    before = seen(a)
    a.set(pk, "replace_allowed_ips=true", "allowed_ip=10.7.0.0/24", "allowed_ip=0.0.0.0/1", "allowed_ip=8000::/1")
    a.ping(1), a.ping(2)  # inside the halves, and c's own address stays c's
    a.set(pk, "replace_allowed_ips=true", "allowed_ip=10.7.0.0/24")
    a.ping(1, ok=False)
    a.set(pk, "replace_allowed_ips=true", "allowed_ip=10.9.0.2/32", "allowed_ip=fd09::2/128")
    a.ping(1)
    assert seen(a) == before, (before, seen(a))
    print("Replace: the prefix moves, the session stays")

    # A bulk flow to b while c comes and goes: the edit stops the pipeline between batches only.
    client, server = background_flow(a, b, 8)
    time.sleep(.5)
    worst = edits = 0
    end = time.time() + 6
    while time.time() < end:
        for step in (lambda: a.set(f"public_key={c.pub}", "remove=true"), lambda: a.add(c, ac)):
            t = time.time()
            step()
            worst, edits = max(worst, time.time() - t), edits + 1
        time.sleep(.01)
    assert client.wait(30) == 0
    moved = int(server.communicate(timeout=30)[0])
    assert moved > 50_000_000, moved
    print(f"Under load: {edits} edits, slowest {worst * 1000:.1f} ms, {moved * 8 / 8e9:.2f} Gbit/s alongside")
    c.set(f"public_key={a.pub}", "remove=true"), c.add(a, ac)
    a.ping(2)

    a.set(pk, "remove=true")
    a.set(pk, "remove=true")
    a.ping(1, ok=False)
    fresh = secrets.token_hex(32)
    b.set(f"public_key={a.pub}", "remove=true")
    a.add(b, fresh), b.add(a, fresh)
    a.ping(1), a.ping(2)
    print("Remove, then a new pair key in the same slot")

    t = time.time()
    a.p.stdin.close()  # as when the controller dies
    assert a.p.wait(5) == 0, a.log
    print(f"Input closed: the interface is gone after {time.time() - t:.2f} s")
    assert "axis" not in sp.check_output(["ip", "-n", a.ns, "-o", "link"], text=True).replace("axis-", "")
finally:
    for e in engines:
        if e.p.poll() is None:
            e.p.kill()
            e.p.wait()
    for n in names:
        sp.run(["ip", "netns", "del", n], stderr=sp.DEVNULL)
    sp.run(["ip", "link", "del", tag], stderr=sp.DEVNULL)
print("Live peers PASS")
