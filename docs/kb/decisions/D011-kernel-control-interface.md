# D011 — Control interface of the kernel data paths

Status: accepted by the owner (2026-12-13, "start the control plane"); phase 2 of D009 (Linux) and step 4 of D010 (Windows), one interface for both.

## Split

`axis-tun` keeps the whole device layer (`device.c`): handshakes, cookies, rekeying, timers, keepalives, the path set, reset tokens, configuration and UAPI. The kernel keeps the session keys it is given and moves data: seal, open, lanes, replay windows, allowed IPs, endpoints, GSO / GRO. The device layer is I/O-free already; kernel mode gives it a different I/O: a control channel instead of a TUN and sockets.

## Lanes

The kernel seals data on lanes 1-15 only, each lane from its own source port (spec 8.5: lanes >= 1 leave from ephemeral ports). Lane 0 belongs to the device layer, which seals its control frames (tokens, probes, answers) there with its own counter, so two counters never meet under one key. The peer learns our address from lane 0, as before. The kernel opens every lane (a userspace peer also sends data on lane 0).

## Channel

Down (service to kernel):

| Command | Content |
|---|---|
| `SET_DEV` | listening port; the service's channel address |
| `SET_PEER` | peer slot; allowed IPs; data endpoints (primary, secondary for duplicated small packets) |
| `ADD_KEY` | peer slot, local index, remote index, send and receive keys (receive accepted at once) |
| `SET_TX` | peer slot, local index of the keypair data is sealed with (after confirmation) |
| `DEL_KEY` | local index |
| `SEND` | a datagram to an address, sent as is: handshakes, cookies, RESET, the device's sealed frames |
| `GET_PEER` | counters: packets / bytes each way, last receive, sends without a key |

Up (kernel to service), as they happen:

| Event | Content |
|---|---|
| `RAW` | a datagram that is not data for a known index: handshakes, cookies, RESET, unknown indices; with its source |
| `FRAME` | an opened control frame or keepalive (payload starts with 0, or is empty); local index, source |
| `KEY_USED` | first authenticated packet under a local index (key confirmation for the device) |
| `ROAM` | authenticated lane-0 data from a different endpoint after source validation, with local index and source |

Polled each tick (10 Hz): per-peer counters drive `axis_device_rx_ok` (liveness) and `axis_device_tx` (rekey on time, handshake on demand when data waited without a key).

Linux: generic netlink (commands as requests, events unicast to the registered service). Windows: IOCTLs (events by inverted call: pended read requests completed per event).

## Order of work

1. Interface header shared by both drivers and the service (`platform/kernel/axis_kif.h`).
2. Linux module: lanes 1-15, several keypairs per peer, events, SEND.
3. `axis-tun` kernel mode on Linux (`DataPath = kernel` in the configuration, or `-M kernel`); acceptance: handshake, rekey across 180 s and a peer restart (RESET) against userspace `axis-tun`, in network namespaces, then on hardware.
4. Windows driver and service, same interface.

## Cost and limits

As of 2026-12-16, the service publishes a complete IPv4 or IPv6 endpoint with `SET_PEER`. A lane-0 keepalive or accepted lane-0 data can update the endpoint. Probes and tokens travel on alternate paths and do not move the session. Linux uses a sequence lock for endpoint snapshots and separate route caches per address family. Windows and macOS use their existing table locks. The service and driver must be updated together. Scoped addresses and kernel duplication of small packets remain open.

## Results, Linux (2026-12-13, VM: kernel 7.0 aarch64, two network namespaces; `platform/linux/kmod/test/kmode-netns.sh`)

Real handshakes from `genkey` identities, no session keys given by hand.

| Check | Result |
|---|---|
| kernel mode <-> userspace axis-tun | ping 5/5 |
| kernel mode <-> kernel mode | ping 5/5, iperf3 13.1 Gb/s |
| 1000 pings over 207 s (rekey at 120 s, latest handshake 100 s before the end) | 1000/1000, the kernel never lacked a send key (tx_nokey 0) |
| userspace peer restarted during 50 Hz ping | 280 ms without replies (RESET through a RAW event) |
| kernel-mode side restarted | 480 ms (device recreated under its fixed name, new handshake) |

The interface takes a fixed name (FILE.conf -> FILE, flags -> axis0, as wg-quick); a device of that name left by an earlier run is replaced; SIGINT / SIGTERM and fatal errors remove it. Not yet: UAPI in kernel mode, IPv6, duplicated small packets, cookie load signal (under_load is 0), several peers tested, hardware.

## Results, Windows (2026-12-13, the D010 test machine; peer: userspace `axis-tun` in WSL2, real handshakes)

The driver carries the same interface over IOCTL on `\\.\AxisCtl`: commands `AXIS_IOC_KIF(c)` with the `axis_kif.h` structs; events by inverted call (the service keeps one `GET_EVENT` read pended; the driver completes it with the next event, or queues up to 256). Up to 16 peers with 3 keypairs each; the peer of a packet is found by longest prefix when it is queued, and a send round takes one peer's run (one destination per WskSendMessages). `SET_DEV` with a port forgets every peer: a new service holds no keys. The service is `core/tools/axis-tun-win.c` (`axis-tun -f CONF`, administrator): the same configuration file and the same kernel-mode loop as Linux (`kmode_core.h`; the transport is one function), addresses and routes through the IP Helper API; it builds with zig for x86_64-windows-gnu and the Win64 NASM AEAD.

| Check | Result |
|---|---|
| Windows service + driver <-> userspace axis-tun | ping 4/5 (the first during the handshake), counters agree, no authentication failure |
| 230 pings at 1 Hz (rekey at 120 s) | 230/230, tx_nokey 0 |
| Windows service killed and restarted during 10 Hz ping | no ping lost (the new service handshakes at once) |
| userspace peer restarted | 2 lost, ~0.7 s (RESET through a RAW event) |
| throughput, same static peer (axis-static), 3 x 8 s, against the driver before D011 | send 1 flow 6.3-6.8 vs 5.7-6.6 Gb/s, receive 1.12-1.15 vs 0.89-1.03 Gb/s: no regression |

Windows OpenSSH ends every process a session started when the session closes, so the deployment form is a Windows service, as wireguard.exe's tunnel service: `axis-tun /installtunnelservice C:\path\NAME.conf` creates `AxisTunnel$NAME` (LocalSystem, automatic start, depends on Nsi and TcpIp, restarted 1 / 2 / 5 s after any failure, log in `%ProgramData%\AXIS\NAME.log`); `/uninstalltunnelservice NAME` stops it (it removes its addresses, routes and kernel keys) and deletes it. Checked on the test machine: alive after the installing session closed (ping 5/5); process killed -> restarted by the service manager, ping 5/5; Windows rebooted -> running 7 s after boot, ping 5/5 once the peer was back, clean stop logged at shutdown; uninstalled -> no process, no address on the adapter, tunnel closed. `make win` builds `build/axis-tun.exe` (zig + nasm). Not yet on Windows: UAPI / show, IPv6, duplicated small packets, cookie load signal, several peers tested.
