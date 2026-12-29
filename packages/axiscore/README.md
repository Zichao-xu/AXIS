# AXIS Core

Build this standalone SDK locally for paired tunnels and C integrations.
`VERSION` names the SDK. Xtrim publishes the apps and their packages.
Use matching protocol and driver interface versions on both ends.

## License

This edition of the AXIS SDK uses AGPL-3.0-only for AXIS-owned code.
Read LICENSE and LICENSING.md before redistribution. Keep LICENSE-MIT for
the earlier contributions and the upstream notices in licenses/. Supply
matching Corresponding Source when conveying covered binaries. For a
modified network program, follow section 13 for remote users.

## Start a tunnel

Use a trusted, paired AXIS profile readable only by its owner. Run with
administrator privileges. Keep the profile available throughout the session.

```sh
bin/axiscore --version
bin/axiscore check /absolute/path/site.conf
bin/axiscore -f /absolute/path/site.conf
```

On Windows run `bin\axiscore.exe`. Use Ctrl-C to stop a foreground tunnel.
For an offline pair, run `axiscore init site.conf` at each end. Exchange and
authenticate the two public .pub files. One end runs
`axiscore pair site.conf other.conf.pub link`. Transfer link to the other end.
Each runs `axiscore pq-import site.conf other.conf.pub link` with its own profile
and the other card. Add Address and ListenPort under [Interface], then add
[Peer] with PublicKey from output line one, PQPeer from lines two and three
joined without spaces, Endpoint and AllowedIPs. Do not share private profiles.
The standalone profile supports up to 16 peers. Use IPv4 for interoperability.

The default `DataPath = auto` tries the installed kernel driver first.
On driver startup failure, control errors or event channel failure, the
engine tears down the old session, rereads the profile and starts a new
handshake in userspace. Expect an interruption and a possible interface
name change. Restart to retry the kernel. Remote packet loss alone does
not trigger a switch. A silent driver stall with healthy control calls can
go undetected. Set `DataPath = kernel` or `DataPath = userspace` under
[Interface] to pin the path. Look for the selected interface in stderr.

## Platform requirements

* Linux (glibc) and OpenWrt (musl) use the AXIS module built for the running
  kernel or /dev/net/tun. Enable TUN; no iproute2 is needed. The OpenWrt
  executable is static. The dynamic library needs musl.
* macOS uses the Apple silicon AXIS kext when available, otherwise utun.
  Intel Macs use utun. The builds target macOS 12 or newer.
* Windows uses the AXIS NDIS driver when installed. Keep the bundled
  Wintun DLL beside axiscore.exe for userspace. Wintun still needs permission
  to create a virtual adapter. If an old driver retains the UDP port,
  reconnecting can use a new local port when every peer has an endpoint.
  Passive listeners need the configured port to be free.

AXIS kernel drivers are separate. See platform/ in the source archive.
The Windows AXIS driver is test-signed and the macOS kext is experimental.
The SDK does not install either or change system security settings.

## C integration

Include `axis/core.h` and link lib/libaxiscore.a or the platform shared
library. Windows includes axiscore.lib for the DLL. Link static Windows
consumers with ws2_32, iphlpapi, bcrypt and advapi32. See example.c.

* `axiscore_version()` returns the SDK version.
* `axiscore_run(engine, profile)` launches the supplied executable, blocks
  until it stops and returns its exit code, or -1 for a launch or wait
  error. Use absolute, administrator-controlled paths. Windows uses drive
  paths in the active ANSI code page. Deploy the executable with the library
  for this API. Use a process manager for independent lifecycle control.
* For in-process integration, the C headers expose the device, handshake,
  allowed IP and packet APIs. The caller owns I/O, time, locking, key
  lifetime and driver selection. Rebuild against the matching headers for
  each release. Do not mix library versions.

Build from the repository on macOS with Xcode, Zig 0.15.2 and NASM using
`packages/axiscore/build.sh linux arm64`. Supported target names are linux,
openwrt, darwin and windows, each with arm64 and amd64. Output is in
core/build/sdk. Run core/tests/hybrid.sh as root only in a disposable Linux
VM with the engine path and matching module path as arguments.
