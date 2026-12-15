# AXIS kernel data path for macOS (D012, experimental)

`axis.kext` seals and opens AXIS data in the kernel; `axis-tun` keeps the handshake and drives it
over a kernel control socket (`org.axis.kif`), as on Linux and Windows (D011). The protocol work is
the shared kernel core, `platform/kernel/kcore.c`; this kext is the macOS I/O around it: an ifnet
`axisN`, a UDP socket, lane workers that seal and send, a receiver that opens and delivers.

IPv4 and IPv6 inside the tunnel over either IPv4 or IPv6 UDP. The IPv6 changes have passed the link check. Hardware validation is pending.

## Requirements

Apple silicon. The kext is ad-hoc signed (no Apple Developer ID), so the Mac must allow it:

1. Shut down, hold the power button, open Options (recoveryOS).
2. Startup Security Utility: Reduced Security, and allow user management of kernel extensions.
3. Terminal (in recoveryOS): `csrutil disable`. Reboot.

This lowers the Mac's protection: any kext can then load. Undo with `csrutil enable` and Full Security.

## Install, run, remove

```
sudo ./install.sh              # copies to /Library/Extensions and loads it (approve and reboot the first time)
sudo axis-tun -f axis.conf     # with DataPath = kernel in [Interface]; the interface is axisN
sudo ./uninstall.sh
```

The interface lives as long as `axis-tun` is connected: it goes when the service exits.

## Build

`make` (Xcode with the macOS SDK); `make check` links the kext against the running kernel without
loading it.
