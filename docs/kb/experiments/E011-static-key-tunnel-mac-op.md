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
