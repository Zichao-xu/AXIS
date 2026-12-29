# 参考实现索引

版本信息查于 2026-12-10（GitHub API）。结论绑定版本；读源码前先核对当前版本。"已收入"表示副本已放在本仓库 `third_party/`。

## 隧道与 WireGuard 系

| 项目 | 语言 | 许可证 | 版本/状态 | 值得读的部分 | 备注 |
|---|---|---|---|---|---|
| Linux 内核 WireGuard（`drivers/net/wireguard/`） | C | GPL-2.0 | 主线内核 | `noise.c` 握手、`timers.c` 定时器、`receive.c`/`send.c` 多核流水线、`allowedips.c` 前缀树、`ratelimiter.c`、`cookie.c` | 基准实现；核心约 4000 行【他人结论 S-WG-01】 |
| WireGuard/wireguard-go | Go | MIT | 无正式 release，按提交跟踪；2026-10 仍在更新 | `device/` 收发与 `conn/` 抽象（可替换 Bind）、`tun/` 各平台 TUN | Tailscale 在其上做了 GSO/GRO（S-DP-09/10） |
| WireGuard/wireguard-nt | C | 见仓库 | 1.1 | Windows 内核态实现 | 2021 起；S-DP-13 |
| WireGuard/wintun | C | 见仓库 | 0.14.1 | Windows 用户态 TUN 驱动 | |
| cloudflare/boringtun | Rust | BSD-3-Clause | 最后 release 2022；2026-06 仍有提交 | `noise/` 无 I/O 的协议状态机 | 状态机与 I/O 分离，便于嵌入 |
| mullvad/gotatun | Rust | MPL-2.0 | v0.11.0（2026-12-08） | boringtun 分叉的工程化改进 | Mullvad 称安卓崩溃率显著下降（厂商自述，S-DP-08） |
| wolfSSL/wolfGuard | C | GPL-2.0 | [Source note](#wolfguard) | `kernel-src/noise.c`、`wolfcrypt_glue.c`（算法替换点） | AES-256-GCM / P-256 / SHA-256；与 WireGuard 不互通；仅 Linux 内核 |
| amnezia-vpn/amneziawg-go | Go | MIT | v3.1.20261116 | 混淆参数（垃圾包、头部随机化、头部保护） | 加密核心不变，只改报文外形 |
| rosenpass/rosenpass | Rust | Apache-2.0 | v0.2.3（2026-08） | 后量子 AKE，结果写入 WireGuard PSK | McEliece（认证）+ Kyber（前向安全）|

## 连接系统

| 项目 | 语言 | 许可证 | 版本 | 值得读的部分 |
|---|---|---|---|---|
| tailscale/tailscale | Go | BSD-3-Clause | v1.106.4（2026-12-04） | `wgengine/magicsock`（同一 socket 上跑打洞、DISCO、WireGuard）、`derp/`、`disco/`、`net/netcheck`、`net/portmapper` |
| n0-computer/iroh | Rust | Apache-2.0 | v1.6.0（2026-12-02） | 打洞作为 QUIC 层操作；relay 路径即 QUIC 路径 |
| n0-computer/noq | Rust | Apache-2.0 | noq-v1.7.0（2026-12-09） | Quinn 硬分叉，多路径 + NAT 穿越扩展 |
| zerotier/ZeroTierOne | C++ | 见仓库 | 1.16.2（2026-05） | VL1（P2P 传输）/ VL2（以太网仿真）分层；root 的角色 |
| slackhq/nebula | Go | MIT | v1.12.0（2026-10） | 证书内嵌 IP 与组、lighthouse、Noise IX 握手、组防火墙 |
| libp2p/go-libp2p | Go | MIT | v0.52.0（2026-11） | DCUtR（经中继协调的同时打开） |

## 密码学库

| 项目 | 语言 | 许可证 | 版本 | 用途 |
|---|---|---|---|---|
| pq-code-package/mlkem-native | C90 + 汇编 | Apache-2.0 / ISC / MIT | v2.1.0（已收入） | ML-KEM，有形式化验证工作（见仓库 proofs，未收入） |
| pq-code-package/mldsa-native | C90 + 汇编 | Apache-2.0 / ISC / MIT | v2.1.0（已收入） | ML-DSA |
| LoupVaillant/Monocypher | C | CC0-1.0 / BSD-2-Clause | 4.0.3（2026-06） | X25519、ChaCha20-Poly1305、BLAKE2b、Ed25519；CustHub 在用；**不含 AES** |
| Mbed-TLS/mbedtls | C | Apache-2.0 / GPL-2.0-or-later | mbedtls-4.3.0（2026-11） | AES-GCM（AES-NI、ARMv8 CE） |
| aws/aws-lc | C + 汇编 | 见仓库 | v5.16.0（2026-12-08） | 高性能 AES-GCM、ML-KEM；体积大 |
| Linux 内核 `arch/x86/crypto/aes-gcm-*.S` | 汇编 | Apache-2.0 OR BSD-2-Clause（该文件） | 6.x | VAES/AVX512 AES-GCM（S-DP-15），可作为用户态实现的参考 |

## 内部

| 项目 | 位置 | 说明 |
|---|---|---|
| CustHub | 已收入 `third_party/custhub-punch`（打洞相关 5 个文件 + KCP）；全量在 `~/.win-clients/src/mesh` | 分析见 `05-custhub-analysis.md` |
| Xtrim | Zichao-xu/Xtrim | Builds the installed client and Mesh with a pinned AXIS core. See [D020](decisions/D020-core-and-product.md) for current ownership. |

## wolfGuard

[wolfSSL/wolfGuard at `ebf6933645bc92ad2bba9c42b6d96a4b7db32897`](https://github.com/wolfSSL/wolfGuard/tree/ebf6933645bc92ad2bba9c42b6d96a4b7db32897) was a reading reference. AXIS uses none of it in builds, tests or experiments. See the [GPL-2.0 license](../../LICENSE-GPL-2.0) from the original import. A full offline AXIS checkout retains that exact tree in Git history.

```sh
git ls-tree -r 82d9f7dbc57653faeec98f938472a69117f5ff05 -- third_party/wolfguard
```
