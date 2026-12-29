# AXIS kernel data path for macOS (D012, experimental)

`axis.kext` seals and opens AXIS data in the kernel; `axis` keeps the handshake and drives it
over a kernel control socket (`org.axis.kif`), as on Linux and Windows (D011). The protocol work is
the shared kernel core, `platform/kernel/kcore.c`; this kext is the macOS I/O around it: an ifnet
`axisN`, a UDP socket, lane workers that seal and send, a receiver that opens and delivers.

IPv4 and IPv6, inside and outside. IPv6 is not accepted on hardware yet.

## Deployment

Installation and removal belong to the host product. Use a matching driver and engine.
Loading it requires reduced system security. The interface lasts until the engine disconnects.

## Build

`make` (Xcode with the macOS SDK); `make check` links the kext against the running kernel without
loading it.
