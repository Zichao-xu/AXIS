# AXIS

Xtrim 自己的网络内核。第一阶段的目标：一条参照 AES 版 WireGuard（wolfGuard）思路、自带后量子加密的点对点隧道。

- **借鉴 wolfGuard**：沿用 WireGuard 的结构（握手、会话与定时器、防重放），数据加密换成 AES-256-GCM 以利用硬件加速。
- **不照搬 wolfGuard**：密钥交换不用 P-256，改为 X25519 + ML-KEM 混合（后量子），之后可加 ML-DSA 认证；不依赖 wolfSSL；C 语言自行实现。
- **多于 WireGuard**：报文带版本号，换算法不必另起协议。

项目刚建立，目前只放了上游代码作为起点，还没有自己的实现。

## third_party/

| 目录 | 来源 | 版本 | 许可证 | 是什么 |
|---|---|---|---|---|
| `wolfguard/` | [wolfSSL/wolfGuard](https://github.com/wolfSSL/wolfGuard) | `ebf6933645bc92ad2bba9c42b6d96a4b7db32897` | GPL-2.0 | WireGuard 的 AES 版：AEAD 由 XChaCha20-Poly1305 换成 AES-256-GCM，ECDH 换成 SECP256R1，摘要换成 SHA2-256。含 Linux 内核模块 `wolfguard.ko` 与配置工具 `wg-fips`，依赖 wolfSSL。**与标准 WireGuard 不互通。** |
| `mlkem-native/` | [pq-code-package/mlkem-native](https://github.com/pq-code-package/mlkem-native) | v2.1.0 `4d69d6b0358e678e3a694ea1bb8404a41770f68e` | Apache-2.0 / ISC / MIT 任选 | ML-KEM（FIPS 203，后量子密钥交换），C90，带 x86 / AArch64 汇编；`mlkem/mlkem_native.c` 单文件即可编译 |
| `mldsa-native/` | [pq-code-package/mldsa-native](https://github.com/pq-code-package/mldsa-native) | v2.1.0 `c9999d77599a9f0f0281ad745ad59a83f177b22c` | Apache-2.0 / ISC / MIT 任选 | ML-DSA（FIPS 204，后量子签名），同上；`mldsa/mldsa_native.c` 单文件即可编译 |
| `custhub-punch/` | custhub（Zichao-xu/custhub） | `d1e8b90`（custhub 38） | GPL-3.0 | custhub 的打洞与 NAT 相关代码：`punch.c` TCP 同时打开打洞、`udp.c` UDP 打洞与 KCP 可靠链路、`nat.c` NAT 类型检测、`upnp.c` UPnP 端口映射、`mesh.h` 共用声明；`vendor/` 为 KCP（MIT）。**原样摘出，依赖 custhub 其余模块，不能单独编译。** |

## 加密方向

- **从第一天就做混合后量子**：密钥交换 = X25519 + ML-KEM，二者任一未被攻破即安全；身份认证加 ML-DSA。对称加密用 AES-256-GCM（量子计算对它影响有限，256 位仍足够）。
- 兼容标准 WireGuard 的做法：经典握手不变，ML-KEM（带 ML-DSA 认证）派生的密钥填进 WireGuard 的预共享密钥（PSK）位，手机上的官方客户端也能用。参考：Tailscale v1.106（2026-12，握手内混合 ML-KEM-768）、NetBird、Mullvad、IETF draft-liu-iotops-pqc-wireguard、Rosenpass（Rust，仅参考设计）。
- 2026-12 有未经证实的传闻称 256 位椭圆曲线（P-256、secp256k1、Curve25519 家族）可能被经典方法攻破，暂无公开论文与实证。因此不采用 wolfGuard 的 SECP256R1 方案，也不让安全性单独依赖任何一条椭圆曲线。

## 注意

- custhub 的代码作者是本项目作者本人，在 AXIS 里可以改用任何许可证，不构成限制；附带的 KCP 是 MIT。
- 真正的限制在 wolfGuard：它是 GPL-2.0，而它依赖的 wolfSSL 是 GPL-3.0。因此 wolfGuard 只作参考（算法替换方案、握手改法），不直接拿来编译；AXIS 用 C 实现（与 custhub 一致：C99、静态、无运行时依赖），不用 Go；AES-GCM 优先摘 mbedTLS 的密码学部分（Apache-2.0 / GPL-2.0-or-later 双许可，x86 AES-NI 与 ARMv8 均有硬件加速），macOS 上也可直接用系统 CommonCrypto。
- wolfGuard 只提供 Linux 内核实现，没有 macOS / Windows / 手机可用的用户态版本。
- 上游更新时按上表的版本号对比后再同步，同步记录写在提交信息里。
