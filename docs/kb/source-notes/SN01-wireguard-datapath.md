# SN01 WireGuard 数据路径：内核版、wireguard-go、boringtun

> 读的版本：wireguard-go b3bc704（2026-10-25）；boringtun 6dcc889（2026-06-15）；内核结构参照 [wolfGuard `kernel-src`](../reference-implementations.md#wolfguard)（与上游同构）。行数为 `wc -l`。

## 1. wireguard-go

### 1.1 发送流水线（`device/send.go` 542 行，文件头注释）

1. 从 TUN 批量读（`RoutineReadFromTUN`，按批组织 `QueueOutboundElementsContainer`）
2. 路由：按目的地址找对端（顺序）
3. 分配随机数（计数器，顺序）
4. 加密（**并行**，工作池）
5. 发送（顺序，按对端保序）

- 【事实】保序靠"容器锁"：顺序消费者尝试拿锁，加密工作者完成后释放；元素在缓冲区前预留传输头空间，原地构造报文。
- 【推断】**只有"分配随机数"必须串行**；加密天然可并行。这是 WireGuard 能用多核的根本原因，也是计数器随机数（而非随机随机数）的工程红利。

### 1.2 Bind 抽象（`conn/conn.go`）

- 【事实】`Bind` 接口：`Open` 返回一组接收函数，`Send(bufs [][]byte, ep Endpoint)` 批量发送，`BatchSize()` 声明批大小；`Endpoint` 由 `ParseEndpoint` 产生并缓存源/目的地址。
- 【推断】这是 wireguard-go 最重要的嵌入点：**路径（Endpoint）对协议核心是不透明的**。Tailscale 正是替换 Bind，把多路径、DERP 都藏进一个"假 Endpoint"后面（见 SN02）。

### 1.3 性能工程占比

| 文件 | 行数 | 内容 |
|---|---|---|
| `device/noise-protocol.go` | 727 | 握手 |
| `device/send.go` + `receive.go` | 1078 | 流水线 |
| `device/timers.go` | 221 | 定时器 |
| `tun/offload_linux.go` | 985 | TUN 侧 GSO/GRO 拆分与合并 |
| `conn/bind_std.go` + `gso_linux.go` | 609 | UDP 批量与 GSO |

- 【推断】**I/O 批量化的代码量已超过握手协议本身**。性能主要来自 I/O 与并行结构，这部分是平台相关的。

## 2. 内核版

- 【事实】`send.c`/`receive.c`/`queueing.c`：每个对端的加解密分发到所有在线 CPU，再经按对端的有序队列发出（与 wireguard-go 同一思想，由内核工作队列实现）。
- 【实测 E003】内核版在测试环境中比 wireguard-go 快约 1.8 倍（10.5 vs 5.9 Gb/s），CPU 约 54% 在 ChaCha20-Poly1305 上。
- 【事实】wolfGuard 的 `kernel-src/compat/` 约千行，用于兼容不同内核版本——内核实现的长期维护成本的直接证据。

## 3. boringtun（`boringtun/src/noise/`，合计 2614 行）

| 文件 | 行数 |
|---|---|
| `handshake.rs` | 940 |
| `mod.rs` | 794 |
| `timers.rs` | 335 |
| `session.rs` | 329 |
| `rate_limiter.rs` | 193 |

- 【事实】`Tunn` 是**无 I/O 的状态机**：`encapsulate(src, dst)`、`decapsulate(...)`、`update_timers` 返回 `TunnResult`（`WriteToNetwork`、`WriteToTunnelV4/V6`、`Done`、`Err`），由调用方负责一切 I/O。
- 【推断】优点：易嵌入、易测试、易移植（这是 GotaTun 继承它的原因）。缺点：接口是**单包、单对端**粒度，批量与多核并行要由外层重新组织——而 E003/E004 显示这两点正是性能关键。
- 【推断】启示：核心的"无 I/O"与"批量 + 并行"并不矛盾，但接口粒度必须是**批**，且要把"串行部分（随机数分配、重放窗口）"和"并行部分（AEAD）"在接口层面分开。

## 4. 小结（供 key-design-questions K2 使用）

- WireGuard 数据路径性能的三个来源：①计数器随机数让加密可并行；②批量 I/O；③平台专用的卸载代码。
- 协议核心（握手 + 会话 + 定时器）在三种实现中都只有 2000–3000 行；**真正的复杂度在 I/O 与并行**。
