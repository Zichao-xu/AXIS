# SN06 Lafourcade 等：A Tale of Two Worlds, a Formal Story of WireGuard Hybridization（USENIX Security 2025）

- 来源：S-R3-01（论文正文 PDF，已全文提取阅读；作者单位含 ANSSI）
- 读的目的：AXIS 最小核心的握手是"经典 + 后量子"混合。这篇是目前对"两条消息的混合 WireGuard 握手"最完整的形式化分析，直接回答"认证也抗量子要付出什么"。

## 1. 他们分析了什么

- 工具：SAPIC+ 一份模型同时生成 ProVerif、Tamarin、DeepSec 三种模型（符号模型，Dolev-Yao 攻击者）。【事实】
- 对象：WireGuard、PQ-WireGuard（Hülsing 等 S&P 2021）、他们修正后的 PQ-WireGuard⋆、以及新提出的 Hybrid-WireGuard。【事实】
- 方法上的贡献：按"泄露哪些密钥的组合"系统枚举（4860 种组合裁剪后评估），用合取范式写出每条性质"最少要泄露哪些密钥才会被破坏"。【事实】

## 2. 发现的问题（对 AXIS 有用的部分）

1. **WireGuard 与 PQ-WireGuard 都不具备身份匿名性**（他们的模型下，发起方、响应方都可被区分）。【他人结论】已知修法有两种：用 PSK 作 mac1 的密钥，或用静态-静态 DH 结果；后量子场景只能用 PSK 那种。
2. **用 PSK 修匿名性，会破坏 WireGuard 的 DoS 防护顺序**：响应方要先解封装、解密出发起方身份，才知道用哪个 PSK 验 mac1。【他人结论】
3. **他们指出 mac1 的 DoS 防护本来就建立在一个错误前提上**：mac1 以对方静态公钥为密钥，前提是公钥保密；公钥一旦被知道（现实中常见），任何人都能构造 mac1 正确的发起报文，迫使响应方做 DH 和解密。【他人结论】→ 对 AXIS：mac1 只能防"不知道公钥的扫描者"，真正的负载保护必须靠 cookie / 限速。
4. PQ-WireGuard 的未知密钥共享（UKS）攻击场景，修法是把双方 KEM 公钥的哈希混入派生。【他人结论】
5. PQ-WireGuard 用了自造的 Dagger（改 SABER，仅 IND-CPA）与确定性封装，作者认为不可取，改用标准 KEM 与概率封装，靠 PSK 早混入保住对"最大泄露"攻击的抵抗。【他人结论】

## 3. Hybrid-WireGuard 的结构

- 双方各有一对静态 X25519 和一对静态 KEM 密钥；仍是**两条消息**。四个 DH 秘密 + 三个 KEM 秘密拼接后进入派生；发起报文里的静态字段是"DH 公钥与 KEM 公钥拼接后的哈希"的加密（放完整 KEM 公钥会超 MTU）。【事实】
- 安全结论：**任何对 Hybrid-WireGuard 某性质的攻击，都必须同时是对 WireGuard 和对 PQ-WireGuard⋆ 的攻击**——即"任一世界成立即安全"，**包括认证**（与 Tailscale 只混前向安全不同）。【他人结论，符号模型】

## 4. 代价：MTU 把算法选择锁死了

论文表 8（含 IPv6 + UDP 头，字节）：

| 协议 | 发起 | 响应 |
|---|---|---|
| WireGuard | 196 | 140 |
| PQ-WG⋆（ML-KEM L1） | 1124 | 1032 |
| Hybrid-WG（ML-KEM L1） | 1156 | 1064 |
| PQ-WG⋆（ML-KEM L3） | 1508 | 1352 |
| Hybrid-WG（ML-KEM L3） | 1540 | 1384 |
| IPv6 最小 MTU | 1280 | |

- 【事实】为塞进 1280：**静态 KEM 只能用 Classic McEliece**（密文 156 字节，但**公钥 524160 字节**）；临时 KEM 只能用 **ML-KEM-512（L1）**。作者在结论中明说：这是任何不处理分片的协议做后量子迁移时的固有问题；要么加消息（失去 WG 两条消息的优势），要么接受算法受限；呼吁研究两条消息能否达到 L3/L5。
- 【他人结论】性能（i7-10510，Rust + liboqs）：发起方 WG 0.49 ms → Hybrid 0.87 ms；响应方 WG 1.11 ms → Hybrid 1.84 ms。
- 【他人结论】Rosenpass 是四条消息的混合（WG + 旁路 PQ 握手写 PSK），作者认为他们的两条消息方案更高效。

## 5. 对 AXIS 最小核心的含义（推断）

1. "认证也抗量子 + 两条消息 + 单包"三者在今天的标准算法下**不能同时取高安全级**：要单包就得 McEliece（半兆公钥，静态密钥分发不可接受）+ ML-KEM-512。这是最小核心的第一个硬约束（core-minimal.md C1）。
2. 有形式化先例可依：若 AXIS 采用"经典 DH 与 KEM 秘密拼接派生"的结构，可沿用这篇的建模方法与 SAPIC+ 工具链做证明，证明成本可估。
3. 匿名性与 DoS 顺序的冲突、mac1 的错误前提，是 WireGuard 本身的问题，AXIS 若照抄会一起继承。
