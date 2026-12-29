# 审阅指南（AXIS E047）

AXIS：对标 WireGuard 的安全传输核心。在 UDP 上运行，使用后量子握手，数据面支持多核。目前只有核心，没有 NAT 穿透、中继和配置分发。

## 从哪里读

| 顺序 | 文件 | 内容 |
|---|---|---|
| 1 | `docs/spec/axis-e047.md` | 当前协议规范，审阅的基准 |
| 2 | `docs/kb/decisions/D005-handshake-organization-proposal.md` | 握手为什么是 3 条消息、无状态响应方。其中的原语和报文尺寸已被 [D013](kb/decisions/D013-one-wire-version.md) 取代，以规范为准 |
| 3 | `docs/kb/decisions/D006-*.md`, `D007-*.md` | 按车道的计数器、自适应多核数据面 |
| 4 | `core/src/handshake.c`、`device.c`、`dataplane.c`、`allowedips.c` | 核心实现 |
| 5 | `core/tools/axis.c`、`core/tools/pipe.h` | 隧道工具与多线程流水线 |
| 6 | `formal/axis_v3.pvm` | ProVerif 模型，含 v3 和 E047 两个变体（`formal/run.sh` 跑全部场景）；`formal/e047_views.pvm` 检查旁观者能关联出什么（范围见规范 §10） |

构建与测试：`cd core && make test`。macOS（AArch64）、Linux AArch64、Linux x86_64 均可（Linux 需 `libssl-dev`；OpenSSL < 3.5 时跳过 ML-KEM 互通）。会跑 AEAD 与 OpenSSL 互通、TSO/GRO、握手篡改、设备层 19 个网络场景（含双线程竞争），并逐字节核对测试向量。

## 最希望被挑战的地方

**协议与密码**
1. 握手链（规范 §6）：有没有哪个字段没进 transcript？receipt 的 AD 是 `sidr || sidi`，CONF 里的 `sidi`、`sidr` 进入了 ck5，这样够吗？
2. Can recorded traffic be recovered if both the pair secret and a retained biscuit key leak? Check the negative control in the v3 model.
3. CONF 重传时，响应方不做公钥运算、直接重发确认（§6.3 第 4 步、§7.3）。这条路径会不会被利用来探测或放大流量？
4. COOKIE 回复用 AES-GCM，nonce 固定为 0，每次的密钥由新的 32 字节随机 salt 派生（§5）。随机数失效、虚拟机快照恢复时，会不会出现同一密钥重复使用？
5. 车道号放在计数器的高 8 位（§8）。nonce 唯一性、窗口宽度（4096 位）、接收端并行乱序提交，这三者放在一起是否成立？
6. 允许地址（§7.6）：接收时只检查非空包的源地址。还有没有别的路径能注入内层包？

**实现**
7. `device.c` 本身不是线程安全的，要求调用方在外面加锁。axis 把密钥对指针拿到锁外去用，靠引用计数（`axis_keypair_put`）保证不被复用或擦除。有没有漏掉归还、或者在锁外读到了设备状态的路径？
8. `pipe.h` 的有序环和工作池：交池和就地处理混用时，能否保证按提交顺序交付？`aead_for()` 是线程本地的 AEAD 副本缓存，用"密钥对地址 + 索引"判断缓存是否有效，这样够不够？
9. `axis` 接收端的 CBPF 按车道号分发数据包，非数据包都交给 0 号套接字。会不会因此出现饿死或绕过？
10. 计时器（§7.2、§7.4）与 WireGuard 的语义是否一致，尤其是同时发起握手的情况，以及失联检测。

## 第一轮审阅（2026-12-11）的处理

| # | 问题 | 结论 | 处理 |
|---|---|---|---|
| 1 | 空闲时旧密钥留存超过 4 分钟 | 属实 | `axis_device_maintain` 每秒运行：biscuit 密钥、Cookie 秘密按时轮换；过期密钥对立即擦除（测试 16） |
| 2 | 换钥回收正在使用的密钥 | 属实 | 交出去的密钥对带引用计数，`axis_keypair_put` 归还；被持有的槽不复用、不擦除（测试 17） |
| 3 | 确认/保活与发送线程共用加密上下文 | 属实（复现：4 万包中 245 个标签错） | 每个槽有设备自用的 `ctl` 上下文（测试 19，双线程） |
| 4 | macOS 把车道 ≥1 的临时端口记成对端地址 | 属实 | macOS 路径同样只用车道 0 更新地址（规范 §7.5） |
| 5 | 持续保活在密钥过期后停止 | 属实 | 持续保活无可用密钥时先发起握手（测试 18） |
| 6 | Linux 上 `make test` 编译失败 | 属实 | Makefile 按平台选汇编与 OpenSSL；已在 Ubuntu x86_64 实跑通过，测试向量跨平台逐字节一致 |

每条修复都做了变异检验：撤掉修复，对应测试失败。

## 已知、不必重复报告的

- Review authenticated enrollment separately. Disclosure of a pair secret permits impersonation. Both provisioning and session establishment rely on ML-KEM.
- 只有 ProVerif 符号模型的证明，没有计算模型（CryptoVerif）的证明。
- 新会话的第一个数据包要等 2 个 RTT（为了前向保密，§7.3）。
- 允许地址表是线性扫描，只适合几十个对端。
- 车道数在启动时确定，运行中不能调整；系统禁用 IPv6 时没有退回 IPv4 的兜底。
- [Archived experiments](https://github.com/Zichao-xu/AXIS/tree/61cbaf6/lab) are outside the build.

## 反馈格式

请按"严重程度（高/中/低）+ 文件:行号或规范章节 + 具体场景（什么输入导致什么错误结果）"给出。理论上的担忧也欢迎，但请注明"未构造出实例"。
