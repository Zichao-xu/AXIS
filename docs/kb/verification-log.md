# 原始资料核验记录

第一轮里只有二手来源的说法，逐条回到一手来源核对。结果：确认 / 修正 / 仍未核实。

| 日期 | 说法（第一轮） | 一手来源 | 结果 |
|---|---|---|---|
| 2026-12-10 | NIST IR 8547 于 2026-10-27 定稿，2030 后弃用、2035 后禁用，取消对更高强度参数的豁免 | csrc.nist.gov/pubs/ir/8547/final；PDF 正文（Table 2 等） | **确认**。定稿日期 2026-10-27。签名表：ECDSA（≥112 位）、EdDSA（≥128 位）、RSA（≥112 位）均为"2030 后弃用、2035 后禁用"；正文说明原计划 2031 年禁用 112 位方案，改为统一弃用全部量子脆弱签名算法。第 3.2 节专门讨论混合密钥建立与混合（双）签名，称其通常是过渡手段、会增加复杂度。对称算法见 2.1.3 / 4.1.3 节。 |
| 2026-12-10 | Tailscale v1.106 在握手中混合 ML-KEM-768，"X25519 与 ML-KEM 任一未破即安全" | tailscale.com/changelog；tailscale/wireguard-go 源码 | **修正**。v1.106.3（2026-12-02）起 v1.106+ 节点间握手含 ML-KEM-768；构造为 `Noise_IKhfs+psk2_25519+MLKEM768`，**只在临时密钥上混合（前向安全）**；身份认证仍只靠 X25519。"任一未破即安全"只对会话机密性成立，对认证不成立。发起报文 1348 字节、响应 1196 字节，靠长度区分版本（见 SN02）。 |
| 2026-12-10 | Tailscale 的 wireguard-go 借 GSO/GRO 达到 10 Gb/s 并超过内核版 | tailscale.com/blog/more-throughput（2023-04-13）、/throughput-improvements（2022-12-13） | **确认并补全**。i5-12400 + 25G 网卡裸机：内核 WG 11.8、wireguard-go 原版 8.36、改进后 13.0 Gb/s；c6i.8xlarge：内核 2.67、改进后 7.32 Gb/s（作者认为受 AWS 限制）。2022 年文章的剖析：非加密开销集中在 UDP 收发与 TUN 读写的系统调用。**注意**：这些剖析针对未批量化的旧版本，E003 显示批量化后加密成为主要开销。 |
| 2026-12-10 | Tailscale 直连成功率"远高于 90%" | tailscale.com/blog/nat-traversal-improvements-pt-1（2025-10-15） | **确认措辞，但无方法**。依据是"内部指标"，未给样本、口径或具体数字。文中列出的失败模式：对称 NAT、多层 NAT、企业防火墙阻断 UDP、CGNAT（短超时、对称映射）、仅能经代理的端点、双方互等的死锁。改进：赞助 FreeBSD PF 的端点无关 NAT、监控 NAT-PMP/PCP 映射纪元、并行探测多路径、优先 IPv6。 |
| 2026-12-10 | 多路径 QUIC 发布为 RFC 10069 | rfc-editor.org/info/rfc10069 | **确认**。标题 *Managing Multiple Paths for a QUIC Connection*，2026-11，Proposed Standard；作者 Liu（编）、Ma、De Coninck（编）、Bonaventure、Huitema、Kühlewind（编）。与 draft-ietf-quic-multipath 的对应关系页面未直接写明（标题一致，高度可能）。 |
| 2026-12-10 | iroh 约 95% 数据量走直连、打洞成功率约 90% | iroh.computer/blog/noq-announcement | **仍未核实**。一手博文没有任何量化数字，只有"数十万台设备"的定性描述。二手说法降级为【传闻】。 |
| 2026-12-10 | noq 在 QUIC 内做 NAT 穿越 | 同上 + noq 源码 | **确认**。实现 n0 版本的 draft-seemann-quic-nat-traversal（个人草案，未定型）；帧见 SN03。 |
| — | Rosenpass 白皮书细节 | 仅有第三方镜像 | **仍未核实**（未取得 rosenpass.eu 官方 PDF）。 |
| — | 内核 VAES+AVX2 AES-GCM 是否随 6.19 发布 | — | **仍未核实**。 |
| 2026-12-10 | Tailscale 的 IKhfs 构造有现成形式化证明 | Noise HFS 规范（S-R3-02）、RWC 2023 幻灯片（S-R3-03）、检索 | **未找到**针对 IKhfs 的专门证明。HFS 规范为非官方草稿；PQNoise 给出通用 KEM 化模式的证明，但未确认覆盖 hfs 组合。两条消息的**全混合**握手有 SN06 的符号模型证明。 |
| 2026-12-10 | Rosenpass 混合方案是几条消息 | S-R3-01 第 7 节 | **确认（他人结论）**：WG + 旁路 PQ 握手，共 4 条消息，每 2 分钟刷新 PSK。 |
| 2026-12-10 | 后量子握手报文能否放进 1280 | S-R3-01 表 8 | **确认受限**：ML-KEM-768 的混合发起报文 1540 字节（含 IPv6+UDP 头），超 1280；单包只能用 ML-KEM-512 + McEliece 静态密钥。Tailscale 的 1348 字节（UDP 负载）同样超 IPv6 最小 MTU。 |
