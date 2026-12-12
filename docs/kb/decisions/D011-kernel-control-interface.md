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

Polled each tick (10 Hz): per-peer counters drive `axis_device_rx_ok` (liveness) and `axis_device_tx` (rekey on time, handshake on demand when data waited without a key).

Linux: generic netlink (commands as requests, events unicast to the registered service). Windows: IOCTLs (events by inverted call: pended read requests completed per event).

## Order of work

1. Interface header shared by both drivers and the service (`platform/kernel/axis_kif.h`).
2. Linux module: lanes 1-15, several keypairs per peer, events, SEND.
3. `axis-tun` kernel mode on Linux (`DataPath = kernel` in the configuration, or `-M kernel`); acceptance: handshake, rekey across 180 s and a peer restart (RESET) against userspace `axis-tun`, in network namespaces, then on hardware.
4. Windows driver and service, same interface.

## Cost and limits

Our roaming is learned by the peer from lane-0 frames only (tokens, probes, keepalives), not from data; a moved node is found at its next frame. IPv6 and duplication of small packets follow after acceptance.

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
