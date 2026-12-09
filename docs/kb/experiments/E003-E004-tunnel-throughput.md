# E003 / E004 隧道吞吐与 CPU 分布：内核 WireGuard、wireguard-go、ESP(AES-GCM / ChaCha20-Poly1305)

- 日期：2026-12-10
- 环境：Mac（M3 Pro）上的 colima Linux 虚拟机（Virtualization.framework，aarch64，4 vCPU，4 GB），内核 6.8.0-117-generic，Ubuntu 24.04 一次性特权容器
- CPU 特性：`aes pmull sha1 sha2 sha3 sha512 …`
- 拓扑：同一虚拟机内两个网络命名空间 a、b，veth 直连；iperf3 单流 TCP，10 秒（预热 2 秒）；perf 全系统采样 4 秒
- wireguard-go：上游提交 b3bc704（2026-10-25），GOOS=linux GOARCH=arm64 编译；TUN 侧 TSO 开启（`tcp-segmentation-offload: on`）
- 脚本与原始输出：`scripts/E003-run.sh`、`scripts/E003-output.txt`、`scripts/E004-run.sh`、`scripts/E004-output.txt`

## 局限（读结果前先看）

- **单机回环**：发送端、接收端、隧道两端共用 4 个 vCPU，测的是"每字节 CPU 成本"，不是链路能力。
- 虚拟机里的数字不等于裸机；但对比（同环境、只换一个变量）有效。
- 64 字节 UDP 测试取的是 iperf3 汇总速率，未细分丢包，只看量级。
- 单流 TCP；多流、多对端场景未测。

## 结果

| 场景 | 吞吐 | 备注 |
|---|---|---|
| 裸 veth（无隧道） | 130–131 Gb/s | 基线 |
| 内核 WireGuard（ChaCha20-Poly1305） | 10.5–10.6 Gb/s | 两次运行一致 |
| wireguard-go（用户态，GSO/GRO） | 5.92 Gb/s | |
| 内核 ESP + AES-256-GCM（`rfc4106-gcm-aes-ce`） | 6.02 Gb/s | 同 veth、传输模式 |
| 内核 ESP + ChaCha20-Poly1305 | 2.74 Gb/s | 同上，只换 AEAD |
| 64 字节 UDP：内核 WireGuard / ESP-AES / ESP-ChaCha | 0.14 / 0.07 / 0.08 Gb/s | 量级相同 |

## CPU 分布（perf，按符号）

**内核 WireGuard**：`chacha_4block_xor_neon` 40%、`poly1305_blocks_neon` 9%、`chacha_permute` 3.7%、`chacha_init_arch` 1.5% → **加密约 54%**；空闲约 7%；内存拷贝、校验和、软中断各 1% 左右。

**wireguard-go**：`chacha20.xorKeyStreamVX` 28%、`poly1305.updateGeneric` 11%（**通用 Go 实现，非汇编**）、`XORKeyStream` 2.3% → **加密约 41%**；`memmove` 5%、TUN 校验和 4.8%、用户态拷贝约 4%；空闲 23%。

**ESP + AES-GCM**：空闲 52%；`pmull_gcm_enc_4x` 4.2%、`pmull_gcm_ghash_4x` 2.8%；自旋锁 6%。
**ESP + ChaCha**：空闲 58%；`chacha_4block_xor_neon` 10.5%、`poly1305_blocks_neon` 2.5%。

## 解读

1. 【实测】**在已做批量 I/O 的实现里，大流量时加密是 CPU 的主要去处**（内核 WG 约 54%，wireguard-go 约 41%）。原假设 H-DP-01"瓶颈在系统调用而不在加密"在此平台上**被推翻**（大流量部分）。Tailscale 2022 年的观察针对的是尚未批量化的 wireguard-go，结论不能外推。
2. 【实测】**同一流水线只换 AEAD：AES-256-GCM 是 ChaCha20-Poly1305 的约 2.2 倍**（ESP 6.0 vs 2.7 Gb/s）。加密算法对单流吞吐有一阶影响。
3. 【实测】**流水线结构的影响更大**：ESP 在两种算法下 CPU 都一半以上空闲（单个 SA 的处理基本串行在一个核上），而 WireGuard 把每个对端的加解密分派到多核、再保序发出，用更慢的 ChaCha 也达到 10.6 Gb/s。
4. 【实测】**小包时算法无关**：64 字节 UDP 三种方案同一量级，瓶颈是每包固定开销（H-DP-01 的"小包"部分成立）。
5. 【实测】wireguard-go 在 ARM64 上 Poly1305 走的是通用实现，属实现缺陷而非设计必然；说明"用户态 vs 内核"的差距里有一部分是库质量。
6. 【推断】对 AXIS 的含义：大流量性能 ≈ 并行结构 × 单核 AEAD 速度；小包性能 ≈ 每包开销（系统调用、头部处理、包装）。两者需要不同的手段，设计时要分开衡量。

## 后续实验（未做）

- 裸机 Linux x86（AES-NI/VAES）与 op 本机上重复 E003/E004（op 上会占用路由器，需挑空闲时段）。
- 多流、多对端；接收端单独计 CPU。
- QUIC 数据报隧道（MASQUE CONNECT-IP 类）同环境对照。
