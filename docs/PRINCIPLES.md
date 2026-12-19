# AXIS 设计原则（草案）

> **连接是不变量，机器和路径是变量。**
>
> 两点之间的安全连接，AXIS keeps the same connection guarantees across machines and paths within the security assumptions of its wire version.机器的形态只影响它跑得多快，不影响连接是什么。

WireGuard 的判断是：隧道应该小到能被一个人读完，加密身份就是路由。AXIS 继承这个判断，并往前多走一步：**连接的形态不应由机器的形态、路径的形态、时代的密码学决定。**下面每一条原则都是这句话的展开，并且都附一个可以检查的判据。

---

## Evaluating changes

The current handshake count, field order, timers and D008 recovery
latency are baselines for experiments. Compare alternatives by measuring
useful delivery, false starts, loss, idle cost and observable metadata.
An extra round trip needs a demonstrated benefit. Fixed length alone
does not establish a privacy failure. Identify the information disclosed
and who can learn it. Keep all eleven principles in force and preserve
the [current specification](spec/axis-e047.md) until a replacement is accepted.
See [recovery comparisons](kb/experiments/E044-slack.md) and
[handshake loss tests](kb/experiments/E045-flights.md).

## 一、形状不随路径变

**1. 不分片。** 每条消息都装得进 IPv6 的最小 MTU，即 1232 字节的 UDP 载荷。约束先于设计：握手之所以是 KEM 先行、三条消息、响应方无状态，正是从这条约束推导出来的。
- 判据：任何新消息超过 1232 字节，就不是 AXIS。

**2. 并行度是本地事务。** 一端有几个核、开几条车道、用不用加密池，对端既不需要知道，也无从知道。两端之间唯一的约定是车道号：它在计数器的最高字节里，同时保证 nonce 唯一、进入认证、供接收端分流。
- 判据：改变一端的线程结构，不需要对端做任何改动，也不需要协商。

## 二、保证不随时代变

**3. Post-quantum key establishment and mandatory pair authentication.** Use fresh ML-KEM-768 for each handshake and authenticate it with a unique 256-bit secret per pair. Reject missing secrets and earlier wire versions. Keep signatures in enrollment.
- Verify both directions of confidentiality and authentication, including secrecy after later disclosure of the pair secret once ephemeral and biscuit keys are erased.
- Accepted trade-off (2026-12-17). Enrollment and transport both use ML-KEM. If it fails, recorded envelopes and handshakes can expose past sessions. Keep that negative control in the model.

**4. 不协商。** 一个版本，一套算法。要改变，就换版本字节和构造字符串，不在线上谈判。
- 判据：协议里没有任何"选择算法"或"能力声明"的字段。

**5. 证明先于直觉。** 凡是涉及保密或认证的设计，都以形式化模型的结论为准。直觉和证明冲突时，改直觉。先例：确认之前不发数据。
- 判据：规范里每一条安全声明，都能指到模型里的一个查询，或者被明确标为"未证明"。

## 三、未认证者得不到任何东西

**6. 认证之前不留状态。** 未认证的输入不能让我们记住任何东西：响应方的状态封进 biscuit 交给对方带回来，Cookie 由来源地址和秘密现场算出。
- 判据：发起方完成认证之前，响应方的内存占用与收到多少条 HELLO 无关。

**7. 沉默。** 认证不过的包不回应。唯一的例外是受压时回 Cookie，它也只回给能通过 mac1 的人。
- 判据：不知道响应方公钥的人，无法让它发出任何一个字节。

**8. 每个比特都在认证之内。** 包头整体作为附加认证数据；握手的每个字段都进入链式密钥。
- 判据：修改线上任何一个字节，结果只能是丢弃。

## 四、一个人读得完

**9. 逻辑一份。** 协议逻辑全平台只有一份。数据面是内核态驱动的：内核里一份（kcore，Linux、Windows、macOS 的驱动共用），用户态里一份（核心的数据面，所有 `axis-tun` 共用，作参照实现和内核路径到位前的后备）。平台差异只允许出现在 I/O 边界（网卡接口、套接字、控制通道、卸载）。
- 判据：同一个行为在内核侧、用户态侧各最多一份实现；新平台只写 I/O。

**10. 常数要有来处。** 每个常数要么来自标准或证明，要么由约束推导出来，要么明确标为"经验值，待推导"。经验值只是过渡状态，不是终点。
- 判据：常数表里没有说不出来源的数。

**11. 小到能被审完。** 协议本身两小时读完；连同密码学胶水、平台和性能机制，一天读完。
- The original review targets are 1,300 protocol lines and 3,500 total lines. The two-hour and one-day reading goals remain unverified.
- [E052 budget decision](kb/experiments/E052-e047-acceptance.md#budget-decision). The reviewed v3 baseline is 1,542 protocol lines and 9,319 total lines, including the [six-line Linux UDP adapter](kb/experiments/E053-openwrt-kernel.md) required by both builds. Permit E047 alone up to 145 additional physical lines in each overlapping count, capped at 1,687 and 9,464 respectively. No unused allowance transfers to other work. A larger change requires a new review.
- AXIS Core hybrid release (approved 2026-12-18). The standalone SDK, driver failure handling and Windows user I/O add 322 net lines to the total only. The limits are 1,687 protocol and 9,786 total. This allowance does not transfer.
- iOS adapter (separate accounting approved 2026-12-19). Track the first increment of 604 physical lines separately, including the five-line iOS entropy fallback in core, the packet interface, the provider, host bridge and build/export scripts. No transfer to the 1,687 protocol or 9,786 base limits. Report Mesh integration separately.
- iOS status transport (separate increment approved 2026-12-19). The 0.1.2 adapter measured 603. Replacing failed status messaging adds 112 net lines to 715, a 111-line increase over the first 604-line limit. Only iOS status code may use this increment.
- iOS exit routing, DNS and core identification (approved 2026-12-19). Track 39 additional physical lines, capped at 754. The protocol and base limits stay unchanged.
- iOS handover and packet queues (approved 2026-12-19). Seven more physical lines for the outer UDP guard, burst buffers and delivery accounting, capped at 761. Protocol and base limits are unchanged.
- iOS single source (2026-12-19). The Flutter host bridge, export script and three registration lines (146 lines) moved to Xtrim, which owns the app. The provider and status transport stay in `platform/ios`. The limit drops to the measured 615. The removed allowance does not transfer.
- Count comments and blank lines. Keep the authentication, failure handling and erasure steps explicit. Run `sh lab/privacy/e047-size.sh` before adoption. After adoption count the integrated tree directly against the same limits.
- 性能机制（TSO/GRO 卸载、多核流水线）不算协议，但也要守预算：它们存在的理由是实测收益（E011：卸载约 2.4 倍；D007：单流约 +35%），收益消失就删。

## AXIS 不是什么

- 不是可配置的加密框架：没有算法套件，没有插件。
- 不是 VPN 产品：内层地址分配、配置分发、账号都在核心之外。
- 不是 WireGuard 的改良版：它继承 WireGuard 的骨架，但出发点是上面那句话；WireGuard 没有、也不需要回答"机器形态和路径形态"的问题。

---

## Historical comparison (2026-12-11, before v3)

| 原则 | 现状 | 差距 |
|---|---|---|
| 1 不分片 | ✓ 最大的消息 1224 字节 | — |
| 2 并行度本地化 | ✓ 车道号是唯一的约定，不协商 | 车道上限 16 是协议预算（每对密钥约 9 KB 防重放状态），不是推导 |
| 3 单一假设 | 保密 ✓，认证 ✗ | 认证只依赖 X25519，属 v2 范围 |
| 4 不协商 | ✓ | — |
| 5 证明先于直觉 | 握手 ✓ | 数据面和计时器未建模；只有符号模型 |
| 6 认证前无状态 | ✓ | — |
| 7 沉默 | ✓ 有一个已声明的例外 | 受压阈值已改为实测能力的一半 ✓ |
| 8 全部认证 | ✓ | — |
| 9 逻辑一份 | ✓ 用户态：macOS 与 Linux 共用全部数据面逻辑，平台差异只在 7 个 I/O 函数；内核：Linux、Windows、macOS 驱动共用 kcore（D012，2026-12-13） | 内核侧与用户态侧各一份数据面，靠同一套测试向量和内核↔用户态互通测试保持一致 |
| 10 常数有来处 | **基本 ✓（本次）** 缓冲与批量由约束推导，受压阈值实测 | 仍是实验得出：每车道 4 个硬件线程（E012/D007 实测）；"每个满负荷源至少 2 个工作线程才交池"（D007 三轮对比） |
| 11 读得完 | **✗** 协议核心 1433 行（上限 1300）；全部 3914 行（上限 3500）（2026-12-12，D008 后） | AEAD 调优（2026-12-12）推过 3500；删掉整包路径和 EVP 后备（−319 行）基本抵消了 D008 的路径集合与重置（+289 行），但协议核心超了 133 行。待 adams 决定：再做减法，还是按 D008 的证据调整预算 |

第一次减法做了什么：合并两条数据路径；`pipe.h` 全平台可用；设备层 `tick` 与 `maintain` 合一；常数逐个找来处，受压阈值从写死的 100 改为实测。行数：工具 966 → 925。下一次减法的候选：AEAD 上下文改成无状态（就能删掉线程本地副本缓存）；把多核默认值的两个实验常数推导出来。
