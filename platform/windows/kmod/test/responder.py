#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Independent AXIS peer for the Windows driver test (D010): an AES-256-GCM implementation of the
# data packet format (spec section 5, wire version 247) with static session keys, answering ICMP
# echo requests addressed to its tunnel address. Usage:
#   responder.py PORT RXKEY TXKEY LOCAL_INDEX REMOTE_INDEX
# RXKEY is the driver's TXKEY. Packets go back to the source of the last valid packet (lane 0).
import socket, struct, sys
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
port, rxk, txk, lidx, ridx = int(sys.argv[1]), bytes.fromhex(sys.argv[2]), bytes.fromhex(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5])
rx, tx = AESGCM(rxk), AESGCM(txk)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(('0.0.0.0', port))
seq, n = 0, 0
def csum(b):
    if len(b) % 2: b += b'\0'
    t = sum(struct.unpack('!%dH' % (len(b) // 2), b))
    while t >> 16: t = (t & 0xffff) + (t >> 16)
    return (~t) & 0xffff
print('responder on udp :%d' % port, flush=True)
while True:
    p, src = s.recvfrom(65535)
    if len(p) < 32 or p[0] != 4 or p[1] != 247 or struct.unpack_from('<I', p, 4)[0] != lidx:
        print('ignored %d B from %s (type %d)' % (len(p), src, p[0] if p else -1), flush=True); continue
    ctr = struct.unpack_from('<Q', p, 8)[0]
    try:
        ip = rx.decrypt(b'\0' * 4 + p[8:16], p[16:], p[:16])
    except Exception:
        print('auth failure from %s' % (src,), flush=True); continue
    n += 1
    if len(ip) < 28 or ip[0] >> 4 != 4 or ip[9] != 1 or ip[20] != 8:
        print('packet %d: lane %d seq %d, %d B, not an echo request' % (n, ctr >> 56, ctr & (2**56 - 1), len(ip)), flush=True); continue
    hl = (ip[0] & 15) * 4
    icmp = bytearray(ip[hl:]); icmp[0] = 0; icmp[2:4] = b'\0\0'; icmp[2:4] = struct.pack('!H', csum(bytes(icmp)))
    hdr = bytearray(ip[:hl]); hdr[12:16], hdr[16:20] = ip[16:20], ip[12:16]; hdr[10:12] = b'\0\0'; hdr[10:12] = struct.pack('!H', csum(bytes(hdr)))
    out = bytes(hdr) + bytes(icmp)
    h = struct.pack('<BBBBIQ', 4, 247, 0, 0, ridx, seq)  # lane 0
    s.sendto(h + tx.encrypt(b'\0' * 4 + struct.pack('<Q', seq), out, h), src); seq += 1
    print('packet %d: lane %d seq %d, echo request %s -> %s, answered' % (n, ctr >> 56, ctr & (2**56 - 1), socket.inet_ntoa(ip[12:16]), socket.inet_ntoa(ip[16:20])), flush=True)
