## AXIS @TAG@ preview

The AXIS core: the engine and its drivers. For an app that connects your devices, use [Xtrim](https://github.com/Zichao-xu/Xtrim).

[Connect two devices](https://github.com/Zichao-xu/AXIS/blob/@TAG@/README.md#connect-two-devices) · [Run the engine from a program](https://github.com/Zichao-xu/AXIS/blob/@TAG@/platform/README.md#interface-to-a-host-application) · [Protocol](https://github.com/Zichao-xu/AXIS/blob/@TAG@/docs/spec/axis-e047.md)

Experimental wire protocol E047 (version 247), with no downgrade. Upgrade all peers and drivers together. Verify downloads with `SHA256SUMS`. The `.debug` and `.dSYM.zip` files hold debug symbols.

| Component | Use |
| --- | --- |
| `axis-linux-*` | Linux engine. Build the optional kernel module from the @TAG@ source. |
| `axis-darwin-*` | macOS engine. |
| `axis-kext-darwin-arm64.zip` | Experimental, ad-hoc signed Apple silicon kernel extension for isolated testing. |
| `axis-windows-*.zip` | Windows service with Wintun fallback and an optional test-signed driver. |
