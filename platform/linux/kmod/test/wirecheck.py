#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# Opens AXIS data packets captured from the kernel device with an independent AES-256-GCM
# (python cryptography), checking the module's wire format against spec section 5:
# header = type 4 | version | 0 0 | receiver index LE32 | counter LE64; AD = header;
# nonce = 4 zero bytes || counter LE64. Usage: tcpdump -w x.pcap ...; wirecheck.py x.pcap KEYHEX
import struct, sys
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
data = open(sys.argv[1], 'rb').read()
key = AESGCM(bytes.fromhex(sys.argv[2]))
off, n, ok, lanes = 24, 0, 0, set()
while off + 16 <= len(data):
    caplen = struct.unpack_from('<I', data, off + 8)[0]
    pkt = data[off + 16: off + 16 + caplen]; off += 16 + caplen
    pkt = pkt[14:]  # Ethernet (veth)
    ihl = (pkt[0] & 15) * 4
    p = pkt[ihl + 8:]
    if len(p) < 32 or p[0] != 4: continue
    n += 1
    ctr = struct.unpack_from('<Q', p, 8)[0]
    try:
        pt = key.decrypt(b'\0' * 4 + p[8:16], p[16:], p[:16]); ok += 1; lanes.add(ctr >> 56)
    except Exception: pass
    if n == 1: print('first: version %d, index %d, lane %d, seq %d, inner %d B, inner version %d' % (p[1], struct.unpack_from('<I', p, 4)[0], ctr >> 56, ctr & ((1 << 56) - 1), len(p) - 32, pt[0] >> 4 if ok else -1))
print('data packets %d, opened %d, lanes %s' % (n, ok, sorted(lanes)))
sys.exit(0 if n and ok == n else 1)
