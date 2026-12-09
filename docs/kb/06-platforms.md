# 06 平台：网络栈、硬件能力与嵌入约束

> 截至 2026-12-10。AXIS 要"可嵌入"，平台约束决定了哪些设计在哪些地方根本做不到。

## 1. macOS / iOS

- 【事实 S-PL-03】Apple 支持的隧道机制是 NetworkExtension 的 `NEPacketTunnelProvider`；需要相应的 entitlement（开发者账号签名）。
- 【他人结论 S-PL-01】有开发者报告：同样的隧道逻辑，经 `NEPacketTunnelProvider` 比手工创建 utun 慢约 4 倍；Apple DTS 回复称目前没有从用户态网络栈直通隧道提供者的快速路径。（单一报告，非系统测量）
- 【他人结论 S-PL-02】Apple 认为 NetworkExtension 是受支持的方式，直接使用 utun 不在支持范围内。
- 【事实 S-IN-02】Xtrim 当前在 macOS 上用 root 守护进程 + utun（wireguard-go），没有走 NetworkExtension（无开发者账号）；仓库里有一份未启用的 NE 实现。
- 【事实，iOS】iOS 只能走 NetworkExtension，且隧道扩展进程有内存上限（数十 MB 级，具体数值随系统版本变化，**待核对**）。
- 【实测 E001】Apple M3 Pro：AES、PMULL、SHA256、SHA3、SHA512 指令均可用。
- 【推断】macOS 上"自由度（utun + root）"与"正规性（NE + 签名）"是取舍；iOS 没有选择。AXIS 若要进 iOS，核心必须能在 NE 进程的内存与 API 约束下运行（Q-PL-01）。

## 2. Linux / OpenWrt

- 【事实】可选内核模块（性能上限最高，GPL-2.0，需维护跨内核兼容层）或用户态（TUN + UDP）。
- 【事实 S-DP-09/10/18】用户态可用 UDP GSO/GRO、TUN offload、`sendmmsg`/`recvmmsg`、io_uring、AF_XDP 降低每包开销（详见 02 章）。
- 【事实】OpenWrt 路由器常见的 musl 静态链接、小闪存、小内存；CustHub 已证明 C 静态程序可覆盖 x86_64、arm64、armv5、mips、mipsel（S-IN-01）。
- 【事实】op 路由器为 BPI-R4（MediaTek MT7988A，四核 Cortex-A73）。
- 【他人结论 S-PL-05/06/07】MT7988 的 EIP-197 加密引擎在 MediaTek 的 feed 里有 look-aside 与 inline 两种模式，社区报告内核崩溃与探测失败；主线 OpenWrt 支持不成熟（详见 02 章 §3.3）。
- 【实测 E002】op 的 Cortex-A73 具备 AES、PMULL、SHA1、SHA2 指令（无 SHA3/SHA512）；大包 AES-256-GCM 约为 ChaCha20-Poly1305 的 2.8 倍，64 字节小包 ChaCha 快约 1.6 倍；ML-DSA-65 签名约 6 ms/次。

## 3. Windows

- 【事实 S-PL-04】WireGuardNT 是 Windows 内核态实现（Windows 10/11，AMD64/x86/ARM64）。
- 【他人结论 S-DP-13】单一用户报告：Wi‑Fi 下 wireguard-go + Wintun 约 95 Mb/s，WireGuardNT 约 600 Mb/s（2021 年）。
- 【他人结论】Tailscale 开发者认为如此深的内核集成有安全风险，并认为 Wintun 本身性能已很高。
- 【事实 S-IN-01】CustHub 支持 Windows 7–11（Win7 需 msvcrt 与单独的平台模块），说明老 Windows 仍在目标用户群中。
- 【推断】Windows 上的性能瓶颈更可能来自用户态 ↔ 驱动的交互方式，而非加密；Win7 无 Wintun 的现代特性，需单独评估（Q-PL-02）。

## 4. Android

- 【事实】`VpnService` 提供 TUN 文件描述符；无需特殊账号。
- 【他人结论 S-DP-08】Mullvad 报告 wireguard-go 曾占其 Google Play 崩溃的 85% 以上，换成 Rust 实现后崩溃率显著下降（厂商自述）。
- 【推断】移动端的关键指标是**电量与唤醒次数**，不是峰值吞吐；WireGuard 每 2 分钟的重新握手、保活包都会影响待机（H-WG-03）。

## 5. 嵌入方式

- 【事实】CustHub 是独立进程 + 本机控制口；Xtrim 是 Go 守护进程 + HTTP 本机接口 + SwiftUI 界面。
- 【推断】"可嵌入"至少有三种形态：独立守护进程（控制接口）、静态库（C ABI）、内核模块。不同宿主（Xtrim 的 macOS App、CustHub 的 Win7 计划任务、路由器、iOS NE 进程）对形态的要求不同。核心是否应设计成**无 I/O 的纯状态机 + 平台注入 I/O**（boringtun 的做法）是待论证的问题（Q-PL-03）。
