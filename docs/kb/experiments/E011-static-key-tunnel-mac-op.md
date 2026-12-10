# E011 静态密钥隧道 Mac↔op 首次跑通（2026-12-10）

工具：`core/tools/axis-tun`（静态密钥、无握手，仅实验用）。Mac = initiator（utun），op = responder（axis0，UDP 51999），MTU 1420，内层 10.79.0.0/30。

## 结果
- 双向加解密、投递正确：op tx 639705 包 = Mac rx 639705 包，rejected 0。
- 延迟（op→Mac ping）0.9–2.4 ms。
- iperf3 -P4 经隧道：op→Mac 357 Mb/s，Mac→op 340 Mb/s；同一对机器裸 LAN 998 Mb/s。
- 瓶颈：op 端 axis-tun 单线程吃满 1 核（sys 为主），Mac 端 68% 未满。即每包一次 tun read/write 系统调用 + 单线程，不是 AEAD（E009：单核 AEAD 6 Gb/s）。

## 平台备注
- op fw4 拒绝来自 axis0（不在任何 zone）的新入站连接；由 op 发起的连接回包正常。本次 iperf3 一律由 op 作客户端，没有改防火墙。

## 决定
数据平面下一步的优化对象是 tun I/O：多队列 tun（IFF_MULTI_QUEUE）+ 每核 worker，及 IFF_VNET_HDR 的 GSO/GRO 批量收发。AEAD 不是当前瓶颈。未做 WireGuard 对照（瓶颈已明确，对照不改变决定）。

## 优化后（同日，offload 版）
改动：Linux 端 TUN 开 IFF_VNET_HDR + TSO/校验和卸载（`core/src/offload.c`：`axis_gso_split` 切大包、`axis_gro` 拼回 TCP），UDP 发送走 UDP_SEGMENT 批量，接收 recvmmsg 64 条/次 + UDP_GRO（若生效），收发各一线程。Mac 端只拆了线程。

| 方向 | 初版 | offload 版 | 裸 LAN |
|---|---|---|---|
| op→Mac | 357 Mb/s | 827 Mb/s | 998 |
| Mac→op | 340 Mb/s | 873 Mb/s | 998 |

- 隧道每包多 60 字节（UDP/IP 28 + AXIS 32），同等条件理论上限约为裸 LAN 的 96%。
- op 线程占用：op→Mac 时发送线程 56%、接收线程 24%；Mac→op 时接收线程 84%。op→Mac 时两端线程都没吃满，也没有丢包、重传（2 次），剩余差距不在 AXIS 线程。
- 发送侧一次读 TUN 平均得到约 6 个线上包；接收侧每次写 TUN 平均 3.9 个包（TCP 拼包生效）。
- **UDP GRO 在 op 上不生效**：收到的消息数等于包数。原因是入口口（lan*/sfp-lan）开着 `rx-gro-list`，内核走 fraglist GRO，交给开了 UDP_GRO 的 socket 前又拆回单包。这是主机设置问题，AXIS 不依赖它：接收批量固定为每次 64 条。关掉 rx-gro-list、打开 rx-udp-gro-forwarding 预计还能再降 op 接收侧开销，未做（属于改 op 网卡设置）。

决定：Linux 数据平面 I/O 采用 vnet_hdr TSO + UDP GSO + 64 条批量接收；多队列 TUN / 多核 worker 暂不做（单核接收在 84%，已接近线速，等有更快链路再说）。
