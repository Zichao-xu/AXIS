# AXIS

WireGuard 回家的连通层：让没有公网条件的用户也能把设备连回家。项目刚建立，目前只放了两份上游代码作为起点，还没有自己的实现。

## third_party/

| 目录 | 来源 | 版本 | 许可证 | 是什么 |
|---|---|---|---|---|
| `wolfguard/` | [wolfSSL/wolfGuard](https://github.com/wolfSSL/wolfGuard) | `ebf6933645bc92ad2bba9c42b6d96a4b7db32897` | GPL-2.0 | WireGuard 的 AES 版：AEAD 由 XChaCha20-Poly1305 换成 AES-256-GCM，ECDH 换成 SECP256R1，摘要换成 SHA2-256。含 Linux 内核模块 `wolfguard.ko` 与配置工具 `wg-fips`，依赖 wolfSSL。**与标准 WireGuard 不互通。** |
| `custhub-punch/` | custhub（Zichao-xu/custhub） | `d1e8b90`（custhub 38） | GPL-3.0 | custhub 的打洞与 NAT 相关代码：`punch.c` TCP 同时打开打洞、`udp.c` UDP 打洞与 KCP 可靠链路、`nat.c` NAT 类型检测、`upnp.c` UPnP 端口映射、`mesh.h` 共用声明；`vendor/` 为 KCP（MIT）。**原样摘出，依赖 custhub 其余模块，不能单独编译。** |

## 注意

- custhub 的代码作者是本项目作者本人，在 AXIS 里可以改用任何许可证，不构成限制；附带的 KCP 是 MIT。
- 真正的限制在 wolfGuard：它是 GPL-2.0，而它依赖的 wolfSSL 是 GPL-3.0。因此 wolfGuard 只作参考（算法替换方案、握手改法），不直接拿来编译；AXIS 用 C 实现（与 custhub 一致：C99、静态、无运行时依赖），不用 Go；AES-GCM 优先摘 mbedTLS 的密码学部分（Apache-2.0 / GPL-2.0-or-later 双许可，x86 AES-NI 与 ARMv8 均有硬件加速），macOS 上也可直接用系统 CommonCrypto。
- wolfGuard 只提供 Linux 内核实现，没有 macOS / Windows / 手机可用的用户态版本。
- 上游更新时按上表的版本号对比后再同步，同步记录写在提交信息里。
