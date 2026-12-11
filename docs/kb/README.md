# AXIS 技术知识库

AXIS 的定位：一个独立、可嵌入、高性能、安全的通用连接引擎，统一承载 Xtrim、CustHub 及未来项目的连接需求。加密隧道是它的基础，不是它的能力边界。

本知识库服务于"先建立认知，再基于第一性原理审视设计空间"。**现阶段不确定算法、协议、模块划分或代码规模。** 以 WireGuard 为基准而非终点，以证据为依据而非偏好。

## 协议规范

**[AXIS v1 核心协议规范](../spec/axis-v1.md)**（线上格式、握手、Cookie、设备状态机、数据面、计时器）与[测试向量](../spec/axis-v1-vectors.txt)。决策过程见 `decisions/`，规范是它们的结论。

## 目录

| 文件 | 内容 |
|---|---|
| [sources.md](sources.md) | 文献与资料总表：每条有编号、原始链接、类型、日期、可信度 |
| [reference-implementations.md](reference-implementations.md) | 参考实现索引：仓库、版本、许可证、值得读的部分 |
| [01-wireguard.md](01-wireguard.md) | WireGuard：设计哲学、协议、源码结构、安全证明、工程局限 |
| [02-derivatives-and-dataplane.md](02-derivatives-and-dataplane.md) | 衍生实现（wolfGuard、AmneziaWG、GotaTun、Rosenpass…）与数据平面、硬件加速 |
| [03-cryptography.md](03-cryptography.md) | 对称加密、后量子标准、混合密钥交换、身份认证、密码学迁移 |
| [04-connectivity-systems.md](04-connectivity-systems.md) | Tailscale、Iroh、ZeroTier、Nebula、libp2p 的连接机制 |
| [05-custhub-analysis.md](05-custhub-analysis.md) | CustHub 现有能力的源码分析：继承什么、重新设计什么 |
| [06-platforms.md](06-platforms.md) | macOS / Linux / Windows / OpenWrt / 移动端的网络栈与硬件能力 |
| [core-minimal.md](core-minimal.md) | **本阶段主文档**：对标 WireGuard 的最小安全传输核心，优势 A1–A6、关键问题 C1–C7 |
| [decisions/](decisions/) | adams 拍板的决定（D001：第一版用 AES-256-GCM；D002：核心不依赖 SoC 专用加密引擎） |
| [core-model.md](core-model.md) | 从各系统提炼的核心模型候选（身份 / 会话 / 路径 / 通道），**候选不是结论** |
| [key-design-questions.md](key-design-questions.md) | 收敛后的六个关键设计问题 K1–K6，每个写明证据与判定实验 |
| [source-notes/](source-notes/) | 源码与论文精读笔记 SN01–SN07（WireGuard 数据路径、Tailscale、noq、CustHub、Nebula、混合 WireGuard 形式化分析、短包 AES-GCM 的本质） |
| [verification-log.md](verification-log.md) | 二手说法回到一手来源的核验记录 |
| [hypotheses.md](hypotheses.md) | 待验证假设清单（每条有验证方法与状态；被推翻的留档） |
| [open-questions.md](open-questions.md) | 尚未回答的问题与设计空间的维度（不含结论） |
| [experiments/](experiments/) | 实验记录：环境、命令、原始输出、解读 |

## 证据分级

每条论述前标明它属于哪一类。读者应能一眼分辨"这是规范写的"还是"这是我们猜的"。

| 标记 | 含义 | 要求 |
|---|---|---|
| 【事实】 | 可从一手来源核对：规范、源码、论文正文、官方文档 | 引用 `sources.md` 编号；源码注明文件 |
| 【实测】 | 我们自己测出来的 | 引用 `experiments/` 里的记录编号；写清环境 |
| 【他人结论】 | 论文、厂商、社区的结论或测量 | 引用来源；厂商自述单独注明"厂商自述" |
| 【推断】 | 我们基于上述材料的推理 | 写出推理依据；不作为设计依据，除非被实验支持 |
| 【假设】 | 尚未验证、但会影响设计的判断 | 必须登记到 `hypotheses.md`，给出验证方法 |
| 【传闻】 | 来源不可核实的说法 | 只记录、不作依据；注明首次见到的日期 |

## 维护规则

1. **保留原始来源**：每条资料记原始 URL、作者、发布日期、访问日期；草案类资料记版本号（如 `-11`）。版权所限，不整段转载原文，用自己的话概括，必要时短引（15 字以内）。
2. **时效性**：密码学标准、封锁对抗、各项目的版本变化很快。涉及"最新"的条目写明截至日期，重读时先核对是否过时。
3. **区分版本**：参考实现的结论绑定具体版本或提交；升级后要重新核对。
4. **结论可推翻**：新证据与旧结论冲突时，不删旧条目，标注"已被 X 推翻"并保留原因。
5. **实验优先**：任何"更快""更安全""更稳"的判断，最终都要落到 `experiments/` 里的可复现实验。

## 当前阶段范围（2026-12-10 起）

AXIS 的长期目标不变，但现阶段只研究"核心的核心"：**对标 WireGuard 的安全传输核心**——密码学、协议结构、身份认证、会话状态机、数据平面与性能。

- 打洞、中继、节点发现、多路径、伪装传输等外围能力**暂不研究，也不为容纳它们提前引入抽象**。
- 已有的外围资料（04、05 章，SN02–SN04 的路径部分，core-model.md，K1/K4/K5/K6）保留归档，不再推进。
- 主文档改为 [core-minimal.md](core-minimal.md)。

## 现状（截至 2026-12-10，第四轮）

- 第一轮：六个方向的资料收集与整理。
- 第二轮：一手来源核验（verification-log）；五份源码精读笔记；四项实验（E001 Mac、E002 op、E003/E004 隧道吞吐与 CPU 分布）；推翻 1 条假设（H-DP-01）；提炼核心模型候选；问题收敛为 K1–K6。
- 第三轮：范围收窄到最小核心；精读 USENIX 2025 混合 WireGuard 形式化分析（SN06）；实验 E005（无 AES 指令时的 AEAD）、E006（路径 MTU 单样本）；问题收敛为 C1–C7（core-minimal.md），其中 C1（握手单包 vs 认证抗量子）与 C2（AEAD 部署面）是决定性取舍。
- 第四轮：D001 定 AES-256-GCM，进入实验性实现（`lab/dpbench`）。E007：op 上小包瓶颈是每包走 OpenSSL 接口的固定开销（509 ns，直接调用 141 ns）；批处理若只是循环无收益；多核近线性（4 核 17 Gb/s）；重放窗口须按批加锁。E008：EIP-197 只能从内核用，用户态无通道；内核实测引擎不工作，D002 记为平台限制。E009：每包驱动自写 + 整块数据直接调用 OpenSSL 汇编内核，op 64 字节 2.5 倍包率、大包 +23%；AEGIS 的优势大半是接口开销。E010（x86 Zen 4）：VAES 让 GCM 大包快 1.6–2.1 倍，且需 OpenSSL 3.5（系统 3.0 没有）；但 AEGIS-256X4 仍领先 GCM 2.6–2.9 倍，属结构性优势；16 核时单会话重放检查先成瓶颈。
