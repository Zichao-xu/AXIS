#!/usr/bin/env python3
"""Check a single TCP flow on an otherwise idle kmode-netns pair during ACK loss."""
import socket
import struct
import subprocess as sp
import sys
import time
from pathlib import Path

ADDR = ("10.77.0.2", 30121)


def server():
    with socket.create_server(ADDR) as listener:
        listener.settimeout(10)
        print("ready", flush=True)
        conn, _ = listener.accept()
        with conn:
            conn.settimeout(10)
            while data := conn.recv(1024):
                conn.sendall(data)


def check():
    # Observe the actual authenticated lane byte on the isolated veth.
    with socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3)) as tap:
        tap.bind(("va", 0))
        with socket.create_connection(ADDR, timeout=8) as conn:
            conn.sendall(b"a")
            if conn.recv(1) != b"a":
                raise RuntimeError("Unexpected TCP echo")
            tc = ["ip", "netns", "exec", "kmb", "tc", "qdisc"]
            sp.run(tc + ["add", "dev", "vb", "root", "netem", "loss", "100%"], check=True)
            try:
                conn.sendall(b"b")
                time.sleep(1)
            finally:
                sp.run(tc + ["del", "dev", "vb", "root"], check=True)
            if conn.recv(1) != b"b":
                raise RuntimeError("Unexpected TCP echo")
            conn.sendall(b"c")
            if conn.recv(1) != b"c":
                raise RuntimeError("Unexpected TCP echo")
            # Linux tcp_info.tcpi_total_retrans, after the first 100 bytes.
            if not struct.unpack_from("=I", conn.getsockopt(socket.IPPROTO_TCP, socket.TCP_INFO, 104), 100)[0]:
                raise RuntimeError("No TCP retransmission observed")
        tap.settimeout(.1)
        lanes = []
        while True:
            try:
                frame, meta = tap.recvfrom(128)
            except TimeoutError:
                break
            if meta[2] != socket.PACKET_OUTGOING or frame[12:14] not in (b"\x08\x00", b"\x86\xdd"):
                continue
            offset = 14 + (20 if frame[14] >> 4 == 4 else 40) + 8
            hdr = frame[offset:offset+16]
            if len(hdr) == 16 and hdr[:2] == bytes((4, 247)) and hdr[15]:
                lanes.append(hdr[15])
        print("TCP data lanes", lanes)
        if not lanes or len(set(lanes)) != 1:
            raise SystemExit("Expected exactly one data lane")


if __name__ == "__main__":
    if "--server" in sys.argv:
        server()
    else:
        with sp.Popen(["ip", "netns", "exec", "kmb", sys.executable,
                       str(Path(__file__).resolve()), "--server"], stdout=sp.PIPE) as peer:
            if peer.stdout.readline() != b"ready\n":
                raise SystemExit("Server failed")
            check()
