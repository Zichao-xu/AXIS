# AXIS on Windows (experimental)

The Windows kernel data path (D010) and its service (D011). The driver is **test-signed**: it
loads only with test signing on, which lowers the system's driver checks. For trying AXIS, not
for production machines.

Release asset `axis-tun-windows-amd64.zip`: `axis-tun.exe`, the driver package (`axis.sys`,
`axis.inf`, `axis.cat`), `install.ps1`, `uninstall.ps1`. As administrator:

```
bcdedit /set testsigning on          (once, then reboot)
powershell -ExecutionPolicy Bypass -File install.ps1
axis-tun /installtunnelservice C:\path\wg0.conf
```

`wg0.conf` is wg-quick's format (see `platform/axis.conf.example`); the service is
`AxisTunnel$wg0`, starts at boot and logs to `%ProgramData%\AXIS\wg0.log`. `axis-tun -f wg0.conf`
runs it in the foreground instead. Remove with `axis-tun /uninstalltunnelservice wg0`, then
`uninstall.ps1`. Up to 16 peers. The current source supports IPv4 and IPv6 inside the tunnel over either IPv4 or IPv6 UDP. Windows IPv6 device validation is pending.

Build: the driver with the WDK (`axis.vcxproj`, see `.github/workflows/windows-driver.yml`),
`axis-tun.exe` with `make -C core win` (zig + nasm).
