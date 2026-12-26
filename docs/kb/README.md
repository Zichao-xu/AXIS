# AXIS 技术知识库

AXIS 的定位：一个独立、可嵌入、高性能、安全的通用连接引擎，统一承载 Xtrim、CustHub 及未来项目的连接需求。加密隧道是它的基础，不是它的能力边界。

本知识库服务于"先建立认知，再基于第一性原理审视设计空间"。**现阶段不确定算法、协议、模块划分或代码规模。** 以 WireGuard 为基准而非终点，以证据为依据而非偏好。

## 协议规范

现行规则（协议版本、何时可离开内核、只发布源码等）在哪份文件，见[对照表](decisions/README.md#where-the-current-rule-is)。

当前协议见 **[E047](../spec/axis-e047.md)** 与[测试向量](../spec/axis-e047-vectors.txt)。决策过程见 `decisions/`，规范是它们的结论。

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
| [core-minimal.md](core-minimal.md) | 立项时的主文档（现行协议见规范）：对标 WireGuard 的最小安全传输核心，优势 A1–A6、关键问题 C1–C7 |
| [decisions/](decisions/README.md) | 负责人拍板的决定，每条一个文件。索引标明哪些仍有效、哪些已被取代 |
| [core-model.md](core-model.md) | 从各系统提炼的核心模型候选（身份 / 会话 / 路径 / 通道），**候选不是结论** |
| [key-design-questions.md](key-design-questions.md) | 收敛后的六个关键设计问题 K1–K6，每个写明证据与判定实验 |
| [source-notes/](source-notes/) | 源码与论文精读笔记 SN01–SN07（WireGuard 数据路径、Tailscale、noq、CustHub、Nebula、混合 WireGuard 形式化分析、短包 AES-GCM 的本质） |
| [verification-log.md](verification-log.md) | 二手说法回到一手来源的核验记录 |
| [hypotheses.md](hypotheses.md) | 待验证假设清单（每条有验证方法与状态；被推翻的留档） |
| [open-questions.md](open-questions.md) | 尚未回答的问题与设计空间的维度（不含结论） |
| [experiments/](experiments/README.md) | 实验记录：环境、命令、原始输出、解读。索引标明是否采用、在实验环境还是真机上做的 |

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

## 现状

项目进展只看 [交接单](../HANDOFF.md)。本知识库记录资料、决定和证据，不记录进度。
