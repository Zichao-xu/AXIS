# SN07 行业怎么做多核隧道数据平面（2026-12-10 调研）

## 两种并行模型
1. **加密并行 + 每对端串行**（内核 WireGuard、wireguard-go）：每设备一组加密 worker 跨核并行，每对端一条保序队列串行收发。单条流也能用多核加密，但 I/O 阶段每方向一个。
2. **车道（lane）**：每条车道 = 读 → 加密 → 写，流钉在一条车道上，车道数按机器核数。
   - Tailscale：2026 下半年 v1.104 之后上 multi-queue，见 making-tailscale-faster。他们原先是"多条独立流挤在一条有序单线程流水线里"。
   - Nebula：`routines` = IFF_MULTI_QUEUE + SO_REUSEPORT，每 routine 一对线程、自带缓冲，仅 Linux。
   - boringtun：n_threads=4、multi-queue TUN、每对端 connected socket。

## 单对端收不散（关键）
- 一个对端只有一个外层 UDP 五元组时，RSS 和 reuseport 都只会落到一个核。LPC24 的 Cilium 测试里，一个 wg 设备多条流**没有 RSS 扩展**；改成多个外层五元组后总吞吐 +~70%。
- 他们提的解法：把内层流 hash 编进外层源端口（同 VXLAN/Geneve 的做法）。代价是对外暴露"有几条流"。
- 单靠 reuseport 解决不了单对端问题：Nebula 和 boringtun 的多 socket 只在多对端时散开。

## I/O 批量（各家共识，AXIS 已做）
- TUN TSO/GSO + UDP GSO/GRO：Tailscale 靠这套达到 10Gb/s，UDP 吞吐 ×4。Nebula 1.12 也加了 offload。
- Tailscale 官方建议入口网卡 `rx-udp-gro-forwarding on rx-gro-list off`，与 E011 的发现一致：rx-gro-list 让 UDP GRO 失效。
- 2026 新优化：小包不再各占一个 64KB 缓冲，原地切片（约 +5%）；writev 向量写；缩短级间队列。

## 来源
- https://tailscale.com/blog/more-throughput
- https://tailscale.com/blog/making-tailscale-faster
- https://tailscale.com/kb/1320/performance-best-practices
- https://nebula.defined.net/docs/config/routines/
- https://docs.rs/crate/boringtun/0.7.1/source/src/device/mod.rs
- https://lpc.events/event/18/contributions/1968/ （LPC24 "WireGuard and GRO?"，Borkmann 等）
- https://mullvad.net/en/blog/2025/12/19/announcing-gotatun-the-future-of-wireguard-at-mullvad-vpn （GotaTun = boringtun fork，未给架构细节）
