# 02 衍生实现、数据平面与硬件加速

> 截至 2026-12-10。

## 1. 衍生实现一览

| 实现 | 改了什么 | 不改什么 | 互通性 | 来源 |
|---|---|---|---|---|
| wolfGuard（wolfSSL） | ECDH Curve25519→P-256；AEAD XChaCha20/ChaCha20-Poly1305→AES-256-GCM；哈希 BLAKE2s→SHA2-256；HMAC、内部哈希、随机数发生器全换 SHA2-256 系 | 协议结构、定时器、配置方式（`wg-fips` 工具） | **与 WireGuard 不互通** | 【事实 S-DP-01】 |
| SafeLogic FIPS wireguard-go | 传输 AEAD 换 AES-GCM，链接其 FIPS 工具链 | 其余 | 只与同类互通 | 【厂商自述 S-DP-05】 |
| wolfSSL 的 WireGuard-Go FIPS | ChaCha/25519/BLAKE2s → AES-GCM/P-256/SHA-256 | 其余 | 只与同类互通 | 【厂商自述 S-DP-06】 |
| AmneziaWG | 握手前发垃圾包；报文类型字段随机化；加随机前缀；可自定义"签名包"模仿别的协议；3.x 起"头部保护"加密明文字段 | 加密核心 | 参数为空时等同 WireGuard | 【事实 S-DP-07】；效果为厂商自述 |
| GotaTun（Mullvad） | Rust 重写（boringtun 分叉），工程稳定性 | 协议 | 互通 | 【厂商自述 S-DP-08】安卓崩溃率从 0.40% 降到 0.01% |
| Rosenpass | 旁路跑后量子 AKE，结果每约 2 分钟写入 WireGuard PSK | WireGuard 本身 | 互通（PSK 位） | 【他人结论 S-CR-12】，见 03 章 |
| Tailscale 的 wireguard-go 分支 | I/O 层：TUN offload、UDP GSO/GRO、校验和优化 | 协议 | 互通 | 【事实 S-DP-09/10】 |

### 1.1 wolfGuard 的性能说法

- 【厂商自述 S-DP-01】wolfSSL 内核模块开启 Intel 汇编优化时，wolfGuard 性能"持平或超过"带 CPU 加速的 WireGuard；不开时略慢但仍可跑满千兆。
- 【他人结论 S-DP-04】OpenWrt 论坛有人指出：在拿到可核查的对比测试之前，性能提升只是理论上的。
- 【推断】wolfGuard 的价值主要在**合规（FIPS）**，不在性能；它证明"在 WireGuard 结构上换算法"工程上可行，但其选择（P-256）与 AXIS 的安全考量不一致（见 03 章 §5 的 ECC 传闻）。

### 1.2 AmneziaWG 说明了什么

- 【推断】一个以"混淆"为卖点的分叉能长期存在并迭代到 3.x，说明 WireGuard 的固定指纹在审查环境下是真实问题。
- 【他人结论 S-DP-07】其手段是"改外形不改内核"。它的抗封锁效果没有找到独立测量（只有厂商与用户报告）。
- 【假设 H-DP-02】在 AXIS 的目标网络（中国大陆出境、校园网、企业网）中，固定指纹的 UDP 协议存活时间显著短于伪装协议。需要实测。

## 2. 用户态 vs 内核态：数据平面的真实瓶颈

- 【他人结论 S-DP-10】用户态 WireGuard 的发送端，相当一部分非加密 CPU 时间花在 UDP `sendmsg()`、TUN `write()`、TUN `read()` 上。
- 【他人结论 S-DP-09】TUN 侧的 TSO/GRO 只对 TCP 有效；UDP 侧的 GSO/GRO 与校验和优化在 Tailscale v1.40 引入。
- 【他人结论 S-DP-09/11/12，原始"10Gb/s"博文待核对】借助 GSO/GRO，wireguard-go 在 c6i.8xlarge 与 i5-12400 上跑到 10 Gb/s 级，并在所测硬件上超过内核版。Tailscale 文档建议在 Linux 上开启 `rx-udp-gro-forwarding`。
- ~~【推断】瓶颈在"每个包的系统开销"，不在加密。~~ **已被 E003/E004 推翻（大流量部分）**：批量化之后，大流量时加密占 41–54% CPU，同结构只换 AEAD 吞吐差 2.2 倍；只有小包时每包开销才主导。见 `experiments/E003-E004-tunnel-throughput.md` 与 hypotheses.md 的"被推翻"一节。

### 2.1 Linux 上可选的数据面技术

| 技术 | 作用 | 对 AXIS 的意义 | 证据 |
|---|---|---|---|
| UDP GSO/GRO（`UDP_SEGMENT`、`UDP_GRO`） | 一次系统调用收发多个 UDP 段 | 用户态实现的首要优化 | 【他人结论 S-DP-09】 |
| TUN 的 `IFF_VNET_HDR` + offload | TUN 侧批量收发大段 | 同上 | 【他人结论 S-DP-10】 |
| `sendmmsg` / `recvmmsg` | 批量收发 | 不支持 GSO 的平台的退路 | 【事实】Linux 手册 |
| io_uring | 异步批量 I/O | 有讨论无 VPN 场景的实测 | 【他人结论】只找到讨论，无对比数据 |
| AF_XDP | 网卡帧直接映射到用户态 | 绕开内核协议栈；需驱动支持；与 TUN 模型不同 | 【事实 S-DP-18】；VPN 场景无直接对比 |
| 内核模块 | 零拷贝、无上下文切换 | 性能上限最高；GPL-2.0；维护跨内核版本的兼容层（wolfGuard 有约 1000 行 compat 头） | 【事实】[wolfGuard `kernel-src/compat`](reference-implementations.md#wolfguard) |

- 【他人结论 S-DP-19】一项工业边缘实测中，内核 WireGuard 在 MTU 1400 时吞吐比 MTU 1000 时低约 43%（特定环境，不可外推）。
- 【假设 H-DP-03】MTU / 分片策略对实际吞吐的影响可能大于加密算法选择。

## 3. 硬件加速

### 3.1 CPU 指令

| 平台 | AES | GHASH（GCM 的乘法） | SHA | 状态 |
|---|---|---|---|---|
| x86（Intel/AMD 近十年） | AES-NI；新 CPU 有 VAES（向量化） | PCLMULQDQ；VPCLMULQDQ | SHA-NI（部分） | 【事实】 |
| ARMv8（Apple M 系列、多数手机、新路由器 SoC） | AES 指令（Crypto Extension） | PMULL | SHA1/SHA2，部分有 SHA3/SHA512 | 【实测 E001】M3 Pro 上 FEAT_AES、FEAT_PMULL、FEAT_SHA256、FEAT_SHA3、FEAT_SHA512 均为 1 |
| 老 MIPS、低端 ARMv7 路由器 | 无 | 无 | 无 | 【推断】此类平台 ChaCha20 通常更快 |

- 【事实 S-DP-15】Linux 内核 2024 年加入 VAES + AVX512/AVX10 的 AES-GCM 实现，作者报告最高提升 162%（Sapphire Rapids，直接调用汇编的用户态基准）；该汇编文件许可证为 Apache-2.0 OR BSD-2-Clause。
- 【事实 S-DP-16】2025-10 的补丁为"有 VAES 无 AVX512"的 CPU（如 AMD Zen 3）加了 VAES+AVX2 路径，报告最高快 74%，目标内核 6.19（**是否已随 6.19 发布未核对**）。

### 3.2 本地实测（E001，Apple M3 Pro，OpenSSL 4.1.1）

| 算法 | 1420 字节包 | 64 字节包 |
|---|---|---|
| AES-256-GCM | 约 5.49 GB/s | 约 0.65 GB/s |
| AES-128-GCM | 约 6.16 GB/s | — |
| ChaCha20-Poly1305 | 约 1.88 GB/s | 约 0.78 GB/s |

- 【实测】大包时 AES-256-GCM 约为 ChaCha20-Poly1305 的 2.9 倍；**64 字节小包时 ChaCha 反而略快**。
- ~~【推断】在 M 系列上加密几乎不是瓶颈，I/O 才是。~~ **已被推翻**：库级基准的单核速度远高于链路，但隧道实测中加密仍是大流量的主要 CPU 去处（E003/E004）。op 上 AES 大包同样快 2.8 倍（E002）。

### 3.3 专用加密引擎

- 【事实 S-PL-05/07】MediaTek MT7988（BPI-R4，即 op 路由器的 SoC）带 Inside Secure EIP-197 加密引擎，MediaTek 的 OpenWrt feed 有 look-aside（注册到内核加密框架）和 inline（IPsec 卸载）两种模式。
- 【他人结论 S-PL-06】社区报告该驱动在 6.12 内核上 inline 模式会导致内核崩溃；主线 OpenWrt 的 safexcel 驱动在该 SoC 上有探测失败的报告。
- 【推断】专用引擎目前只对 IPsec（xfrm）路径成熟，对自定义隧道协议难以利用；且 look-aside 模式每次调用有提交/中断开销，小包可能不如 CPU 指令。**不应作为近期设计依据**，但值得跟踪。

## 4. 待验证问题（登记于 hypotheses.md）

- H-DP-01：在目标硬件上，用户态数据面的瓶颈是系统调用而非加密。
- H-DP-02：固定指纹 UDP 协议在目标网络中的存活时间显著短于伪装协议。
- H-DP-03：MTU / 分片策略对吞吐的影响大于算法选择。
- H-CR-01：在 op（MT7988，Cortex-A73）上，AES-256-GCM 的吞吐与能耗优于 ChaCha20-Poly1305。
