# AXIS on Windows (experimental)

The Windows kernel data path (D010) and its service (D011). The driver is **test-signed**: it
loads only with test signing on, which lowers the system's driver checks. For trying AXIS, not
for production machines.

Use `axis-windows-amd64.zip` or `axis-windows-arm64.zip` for the full AXIS package.
Run `axis.exe` for the dashboard and `axis.exe status` for a snapshot.
The compatibility packages (`axis-tun-windows-*.zip`) omit the terminal client.

Keep `wintun.dll` beside `axis-tun.exe` for automatic userspace fallback.
The test-signed AXIS driver is optional. The following steps are for driver testing.

Both include `axis-tun.exe`, the driver package (`axis.sys`,
`axis.inf`, `axis.cat`), `install.ps1`, `uninstall.ps1`. As administrator:

```
bcdedit /set testsigning on          (once, then reboot)
powershell -ExecutionPolicy Bypass -File install.ps1
axis-tun /installtunnelservice C:\path\wg0.conf
```

`wg0.conf` is wg-quick's format (see `platform/axis.conf.example`); the service is
`AxisTunnel$wg0`, starts at boot and logs to `%ProgramData%\AXIS\wg0.log`. `axis up -f wg0.conf` (or `axis-tun -f wg0.conf` in a compatibility package)
runs it in the foreground instead. Remove with `axis-tun /uninstalltunnelservice wg0`, then
`uninstall.ps1`. Standalone profiles support 16 IPv4 peers. The shared driver source
has 100 slots for managed Mesh. Windows driver validation at this capacity
is pending. Use matching service and driver builds.

Build: the driver with the WDK (`axis.vcxproj`, see `.github/workflows/windows-driver.yml`),
`axis-tun.exe` with `make -C core win` (zig + nasm).
