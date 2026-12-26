# AXIS on Windows (experimental)

The Windows kernel data path (D010) and its service (D011). The driver is **test-signed**: it
loads only with test signing on, which lowers the system's driver checks. For trying AXIS, not
for production machines.

Build the engine and driver from the same commit (see below). Keep `wintun.dll`
beside `axis.exe` for userspace fallback. For the packaged client, use
[Xtrim](https://github.com/Zichao-xu/Xtrim).

For driver testing, put `axis.sys`, `axis.inf`, `axis.cat`, `install.ps1`
and `uninstall.ps1` together. As administrator:

```
bcdedit /set testsigning on          (once, then reboot)
powershell -ExecutionPolicy Bypass -File install.ps1
axis /installtunnelservice C:\path\wg0.conf
```

`wg0.conf` is wg-quick's format (see `platform/axis.conf.example`); the service is
`AxisTunnel$wg0`, starts at boot and logs to `%ProgramData%\AXIS\wg0.log`. `axis -f wg0.conf`
runs it in the foreground instead. Remove with `axis /uninstalltunnelservice wg0`, then
`uninstall.ps1`. Standalone profiles support 16 IPv4 peers. The shared driver source
has 100 slots for a controller such as Xtrim. Windows driver validation at this capacity
is pending. Use matching service and driver builds.

Build: the driver with the WDK (`axis.vcxproj`, see `.github/workflows/windows-driver.yml`),
`axis.exe` with `make -C core win` (zig + nasm).
