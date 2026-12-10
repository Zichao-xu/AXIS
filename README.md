# AXIS

独立、可嵌入、高性能、安全的通用连接引擎，统一承载 Xtrim、CustHub 及未来项目的连接需求。加密隧道是它的基础，不是它的能力边界。

**当前阶段：最小安全传输核心的实验性实现。** 只做对标 WireGuard 的安全传输核心；第一版数据加密定为 AES-256-GCM（docs/kb/decisions/D001），实验代码在 `lab/`（可丢弃），用实测结果决定最终设计。打洞、中继、多路径等外围能力暂不做。以 WireGuard 为基准而非终点，以证据为依据而非偏好；所有技术选择最终都要通过实验验证。

- 知识库：[`docs/kb/`](docs/kb/README.md)（资料总表、参考实现索引、六个方向的整理、待验证假设、开放问题、实验记录）
- 证据分级：事实 / 实测 / 他人结论 / 推断 / 假设 / 传闻，见知识库说明

## third_party/

| 目录 | 来源 | 版本 | 许可证 | 是什么 |
|---|---|---|---|---|
| `wolfguard/` | [wolfSSL/wolfGuard](https://github.com/wolfSSL/wolfGuard) | `ebf6933645bc92ad2bba9c42b6d96a4b7db32897` | GPL-2.0 | WireGuard 的 AES 版：AEAD 由 XChaCha20-Poly1305 换成 AES-256-GCM，ECDH 换成 SECP256R1，摘要换成 SHA2-256。含 Linux 内核模块 `wolfguard.ko` 与配置工具 `wg-fips`，依赖 wolfSSL。**与标准 WireGuard 不互通。** |
| `mlkem-native/` | [pq-code-package/mlkem-native](https://github.com/pq-code-package/mlkem-native) | v2.1.0 `4d69d6b0358e678e3a694ea1bb8404a41770f68e` | Apache-2.0 / ISC / MIT 任选 | ML-KEM（FIPS 203，后量子密钥交换），C90，带 x86 / AArch64 汇编；`mlkem/mlkem_native.c` 单文件即可编译 |
| `mldsa-native/` | [pq-code-package/mldsa-native](https://github.com/pq-code-package/mldsa-native) | v2.1.0 `c9999d77599a9f0f0281ad745ad59a83f177b22c` | Apache-2.0 / ISC / MIT 任选 | ML-DSA（FIPS 204，后量子签名），同上；`mldsa/mldsa_native.c` 单文件即可编译 |
| `fiat/` | [mit-plv/fiat-crypto](https://github.com/mit-plv/fiat-crypto)（取自 ring 0.17.14 的 `third_party/fiat/curve25519_64.h`） | ring 0.17.14 随附版本 | Apache-2.0 / MIT / BSD-1 任选 | Curve25519 域运算（形式化验证生成的 C），AXIS 的 X25519 在其上实现（`core/src/x25519.c`） |
| `libaegis/` | [aegis-aead/libaegis](https://github.com/aegis-aead/libaegis) | `9cbf48a77c32184b0695e7f87389add8c862adc0` | MIT | AEGIS-128L/256 及多路版本的 C 实现，运行时按 CPU 选 AES-NI / VAES / ARM Crypto；作为 AES-256-GCM 的性能挑战者 |
| `custhub-punch/` | custhub（Zichao-xu/custhub） | `d1e8b90`（custhub 38） | GPL-3.0 | custhub 的打洞与 NAT 相关代码：`punch.c` TCP 同时打开打洞、`udp.c` UDP 打洞与 KCP 可靠链路、`nat.c` NAT 类型检测、`upnp.c` UPnP 端口映射、`mesh.h` 共用声明；`vendor/` 为 KCP（MIT）。**原样摘出，依赖 custhub 其余模块，不能单独编译。** |

## 加密方向（初步想法，尚未论证，详见 docs/kb/03-cryptography.md）

- **倾向混合后量子**：密钥交换 = X25519 + ML-KEM，二者任一未被攻破即安全；身份认证候选 ML-DSA 或 KEM 隐式认证。对称加密候选 AES-256-GCM 与 ChaCha20-Poly1305，按目标平台的实验结果决定（量子计算对 256 位对称加密影响有限）。
- 兼容标准 WireGuard 的做法：经典握手不变，ML-KEM（带 ML-DSA 认证）派生的密钥填进 WireGuard 的预共享密钥（PSK）位，手机上的官方客户端也能用。参考：Tailscale v1.106（2026-12，握手内混合 ML-KEM-768）、NetBird、Mullvad、IETF draft-liu-iotops-pqc-wireguard、Rosenpass（Rust，仅参考设计）。
- 2026-12 有未经证实的传闻称 256 位椭圆曲线（P-256、secp256k1、Curve25519 家族）可能被经典方法攻破，暂无公开论文与实证。因此不采用 wolfGuard 的 SECP256R1 方案，也不让安全性单独依赖任何一条椭圆曲线。

## 注意

- custhub 的代码作者是本项目作者本人，在 AXIS 里可以改用任何许可证，不构成限制；附带的 KCP 是 MIT。
- 真正的限制在 wolfGuard：它是 GPL-2.0，而它依赖的 wolfSSL 是 GPL-3.0。因此 wolfGuard 只作参考（算法替换方案、握手改法），不直接拿来编译；实现语言不用 Go（已定），倾向 C（与 CustHub 一致）；具体的密码学库选择留待研究结论。
- wolfGuard 只提供 Linux 内核实现，没有 macOS / Windows / 手机可用的用户态版本。
- 上游更新时按上表的版本号对比后再同步，同步记录写在提交信息里。
