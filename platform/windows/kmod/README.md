# AXIS on Windows (experimental)

The Windows kernel data path (D010) and its engine (D011). The driver is **test-signed**: it
loads only with test signing on, which lowers the system's driver checks. For trying AXIS, not
for production machines.

Build the engine and driver from the same commit (see below). Keep `wintun.dll`
beside `axis.exe` for userspace fallback. For the packaged client, use
[Xtrim](https://github.com/Zichao-xu/Xtrim).

The host product supplies the matching driver, installer and tunnel service. The reference engine
uses `axis -f -` under a controller. Windows hardware validation at full capacity is pending.

Build: the driver with the WDK (`axis.vcxproj`, see `.github/workflows/windows-driver.yml`),
`axis.exe` with `make -C core win` (zig + nasm).
