# 资料总表

访问日期均为 2026-12-10，除非另注。类型：规范 / 论文 / 草案 / 官方文档 / 官方博客 / 厂商自述 / 二手报道 / 社区。可信度：A 一手且经同行评审或正式标准；B 一手官方材料；C 二手或厂商自述；D 不可核实。

## WireGuard 本体

| 编号 | 资料 | 类型 | 日期 | 可信度 | 链接 |
|---|---|---|---|---|---|
| S-WG-01 | Donenfeld, *WireGuard: Next Generation Kernel Network Tunnel*（NDSS 2017 正式版） | 论文 | 2017-02 | A | https://www.ndss-symposium.org/wp-content/uploads/2017/09/ndss2017_04A-3_Donenfeld_paper.pdf |
| S-WG-02 | 同上，作者站点持续修订版（含后续修订） | 论文修订稿 | 持续 | B | https://www.wireguard.com/papers/wireguard.pdf |
| S-WG-03 | WireGuard 协议页 | 官方文档 | — | B | https://www.wireguard.com/protocol/ |
| S-WG-04 | WireGuard Known Limitations | 官方文档 | — | B | https://www.wireguard.com/known-limitations/ |
| S-WG-05 | WireGuard Formal Verification 汇总页 | 官方文档 | — | B | https://www.wireguard.com/formal-verification/ |
| S-WG-06 | Donenfeld & Milner, Tamarin 符号化证明 | 论文 | 2017 | B | https://www.wireguard.com/papers/wireguard-formal-verification.pdf |
| S-WG-07 | Dowling & Paterson, *A Cryptographic Analysis of the WireGuard Protocol*（ACNS 2018） | 论文 | 2018 | A | https://eprint.iacr.org/2018/080.pdf |
| S-WG-08 | Lipp, Blanchet, Bhargavan, *A Mechanised Cryptographic Proof of the WireGuard VPN Protocol*（IEEE EuroS&P 2019，CryptoVerif） | 论文 | 2019 | A | https://hal.archives-ouvertes.fr/hal-02396640 |
| S-WG-09 | WireGuard Performance 页 | 官方文档 | 旧 | B | https://wireguard.com/performance/ |
| S-WG-10 | WireGuard netdev 2022 论文/报告 | 论文 | 2022 | B | https://www.wireguard.com/papers/wireguard-netdev22.pdf |
| S-WG-11 | Mullvad 工程师在 WireGuard 邮件列表讨论身份隐藏的前向安全 | 社区 | 2019 | C | https://lore.kernel.org/all/CANTUoecyXtor1+craGG0dacSvnCewT55Fcwqwfho9f0SvH=iqg@mail.gmail.com/ |
| S-WG-12 | *WireGuard and forward secrecy for clients*（博客） | 社区 | — | C | https://www.dustri.org/b/wireguard-and-forward-secrecy-for-clients.html |
| S-WG-13 | LPC 2024 WireGuard 性能报告 | 会议报告 | 2024 | B | https://lpc.events/event/18/contributions/1968/attachments/1534/3213/LPC24_%20WireGuard_perf.pdf |
| S-WG-14 | Noise Protocol Framework 规范（rev 34） | 规范 | 2018 | A | https://noiseprotocol.org/noise.html |

## 衍生实现与数据平面

| 编号 | 资料 | 类型 | 日期 | 可信度 | 链接 |
|---|---|---|---|---|---|
| S-DP-01 | wolfSSL/wolfGuard README（算法替换表） | 官方文档 | 2026-11 | B | https://github.com/wolfSSL/wolfGuard |
| S-DP-02 | wolfSSL 博客：wolfGuard 介绍 | 厂商自述 | 2026 | C | https://www.wolfssl.com/?p=46787 |
| S-DP-03 | wolfSSL 博客：wolfGuard 更新 | 厂商自述 | 2026 | C | https://www.wolfssl.com/?p=47888 |
| S-DP-04 | OpenWrt 论坛：WolfGuard using (hw) AES256 crypto | 社区 | 2026 | C | https://forum.openwrt.org/t/wolfguard-a-fork-of-wireguard-using-hw-aes256-crypto/249641 |
| S-DP-05 | SafeLogic：wireguard-go FIPS 补丁 | 厂商自述 | — | C | https://www.safelogic.com/use-cases/wireguard-go |
| S-DP-06 | wolfSSL 博客：用 wolfCrypt 实现 WireGuard-Go FIPS | 厂商自述 | — | C | https://www.wolfssl.com/?p=44579 |
| S-DP-07 | AmneziaWG 官方文档 | 官方文档 | 2026 | B | https://docs.amnezia.org/documentation/amnezia-wg |
| S-DP-08 | Mullvad：Announcing GotaTun | 厂商自述 | 2025-12-19 | C | https://mullvad.net/en/blog/2025/12/19/announcing-gotatun-the-future-of-wireguard-at-mullvad-vpn |
| S-DP-09 | Tailscale：More throughput（UDP GSO/GRO） | 官方博客 | 2023 | B | https://tailscale.com/blog/more-throughput |
| S-DP-10 | Tailscale：Throughput improvements（TUN offload） | 官方博客 | 2022-12 | B | https://tailscale.com/blog/throughput-improvements |
| S-DP-11 | Tailscale：Making Tailscale faster | 官方博客 | 2026-09-22 | B | https://tailscale.com/blog/making-tailscale-faster |
| S-DP-12 | Tailscale 性能最佳实践（ethtool UDP GRO 设置） | 官方文档 | — | B | https://tailscale.com/docs/reference/best-practices/performance |
| S-DP-13 | WireGuardNT 发布公告 | 官方 | 2021-08 | B | https://lists.zx2c4.com/pipermail/wireguard/2021-August/006887.html |
| S-DP-14 | Mullvad：Try WireGuardNT | 厂商自述 | 2021-10 | C | https://mullvad.net/en/blog/2021/10/28/try-wireguardnt-better-windows-performance |
| S-DP-15 | Linux 内核 x86 AES-GCM VAES/AVX512 补丁（Biggers） | 源码/邮件列表 | 2024-05 | A | https://lkml.iu.edu/hypermail/linux/kernel/2405.1/00132.html |
| S-DP-16 | Linux 内核 VAES+AVX2 AES-GCM 补丁（目标 6.19） | 邮件列表 | 2025-10 | B | https://lkml.iu.edu/hypermail/linux/kernel/2510.1/05762.html |
| S-DP-17 | Phoronix：AES-GCM 最多快 162% | 二手报道 | 2024 | C | https://phoronix.com/news/AES-GCM-Faster-AVX-VAES |
| S-DP-18 | Linux 内核 AF_XDP 文档 | 官方文档 | — | A | https://docs.kernel.org/networking/af_xdp.html |
| S-DP-19 | 工业边缘 WireGuard 实测（MTU 影响） | 论文预印本 | 2025-12 | C | https://arxiv.org/pdf/2512.10135 |
| S-DP-20 | 5G UPF 数据面 I/O 模式对比（AF_PACKET/AF_XDP/DPDK） | 论文预印本 | 2026 | C | https://arxiv.org/pdf/2608.14589 |

## 密码学

| 编号 | 资料 | 类型 | 日期 | 可信度 | 链接 |
|---|---|---|---|---|---|
| S-CR-01 | FIPS 203：ML-KEM | 标准 | 2024-08 | A | https://csrc.nist.gov/pubs/fips/203/final |
| S-CR-02 | FIPS 204：ML-DSA | 标准 | 2024-08 | A | https://csrc.nist.gov/pubs/fips/204/final |
| S-CR-03 | FIPS 205：SLH-DSA | 标准 | 2024-08 | A | https://csrc.nist.gov/pubs/fips/205/final |
| S-CR-04 | NIST 选定 HQC 为第五个算法（报道） | 二手报道 | 2025-03 | C | https://www.securityweek.com/nist-announces-hqc-as-fifth-standardized-post-quantum-algorithm/ |
| S-CR-05 | FIPS 206（FN-DSA）进展：NIST pqc-forum | 官方论坛 | 2025–2026 | B | https://groups.google.com/a/list.nist.gov/g/pqc-forum/c/1HXzjlMUU6Y/m/HUXz-ml0AQAJ |
| S-CR-06 | NIST IR 8547 定稿解读（2030 弃用 / 2035 禁用） | 二手报道 | 2026-10-28 | C | https://www.helpnetsecurity.com/2026/10/28/nist-post-quantum-cryptography-migration-roadmap/ |
| S-CR-07 | 同上，CSA 研究笔记 | 二手 | 2026-10-30 | C | https://labs.cloudsecurityalliance.org/research/csa-research-note-nist-ir8547-pqc-transition-20261030-csa-st/ |
| S-CR-08 | NIST 12-03 表态将出更激进的弃用时间表（报道） | 二手报道 | 2026-12 | C | https://casrai.org/news/nist-evaluates-accelerated-post-quantum-cryptography-deprecation-timeline-2026 |
| S-CR-09 | X-Wing 混合 KEM 草案（draft-connolly-cfrg-xwing-kem-11） | 草案 | 2026-09 | B | https://datatracker.ietf.org/doc/html/draft-connolly-cfrg-xwing-kem |
| S-CR-10 | Angel, Dowling, Hülsing, Schwabe, Weber, *Post Quantum Noise*（CCS 2022） | 论文 | 2022 | A | https://www.cryptojedi.org/papers/pqnoise-20220519.pdf |
| S-CR-11 | Hülsing, Ning, Schwabe, Weber, Zimmermann, *Post-quantum WireGuard*（IEEE S&P 2021） | 论文 | 2021 | A | https://eprint.iacr.org/2020/379 |
| S-CR-12 | Rosenpass 白皮书（第三方镜像，待核对官方版） | 论文/白皮书 | — | C | https://bienkma.github.io/books/rosenpass-whitepaper.pdf |
| S-CR-13 | Lafourcade 等，Hybrid-WireGuard（USENIX Security 2025） | 论文 | 2025 | A | https://www.usenix.org/system/files/usenixsecurity25-lafourcade.pdf |
| S-CR-14 | IETF 草案：A Post-Quantum Bootstrap Profile for WireGuard（draft-liu-iotops-pqc-wireguard-01） | 草案（个人提交） | 2026 | C | https://www.ietf.org/archive/id/draft-liu-iotops-pqc-wireguard-01.html |
| S-CR-15 | KyberSlash（TCHES 2025） | 论文 | 2025 | A | https://kyberslash.cr.yp.to/kyberslash-20250115.pdf |
| S-CR-16 | KyberSlash 补丁后泄漏转移到功耗（ePrint 2024/1049） | 论文 | 2024 | B | https://eprint.iacr.org/2024/1049 |
| S-CR-17 | AEGIS AEAD 草案（draft-irtf-cfrg-aegis-aead-18） | 草案 | 2025-10 | B | https://www.ietf.org/archive/id/draft-irtf-cfrg-aegis-aead-18.html |
| S-CR-18 | 文章：256-bit Elliptic Curves Broken?（转述未证实的经典攻击传闻） | 二手 | 2026-12-07 | D | https://postquantum.com/security-pqc/256-bit-elliptic-curves-broken/ |
| S-CR-19 | 文章：Is P-256 Broken? | 二手 | 2026-12 | D | https://postquantum.com/post-quantum/is-p256-broken/ |
| S-CR-20 | Google Quantum AI：联网量子计算机攻击 secp256k1 估算（Decrypt 报道） | 二手报道 | 2026-12-08 | C | https://decrypt.co/384889/google-13-quantum-computers-crack-bitcoin-21-seconds |
| S-CR-21 | 量子比特需求估算追踪表 | 社区 | 持续 | C | https://www.postquantumsecurity.org/trackers/qubit-estimates.html |
| S-CR-22 | Tailscale v1.106 握手加入 ML-KEM-768（报道） | 二手报道 | 2026-12 | C | https://runtimewire.com/article/tailscale-v1-106-adds-post-quantum-protection-to-wireguard-handshakes |
| S-CR-23 | NetBird：内置后量子密钥交换（ML-KEM，写入 PSK） | 官方文档 | 2026 | B | https://netbird.io/knowledge-hub/post-quantum-key-exchange-ml-kem |
| S-CR-24 | NSA 后量子通告对 WireGuard 的影响（博客解读） | 二手 | 2026-12 | D | https://thecybersecguru.com/advisory/nsa-post-quantum-advisory-vpn/ |
| S-CR-25 | pq-code-package/mlkem-native、mldsa-native 仓库与文档 | 源码/文档 | 2026-11 | B | https://github.com/pq-code-package/mlkem-native |

## 连接系统

| 编号 | 资料 | 类型 | 日期 | 可信度 | 链接 |
|---|---|---|---|---|---|
| S-CN-01 | Tailscale：How NAT traversal works | 官方博客 | 2020-08-21 | B | https://tailscale.com/blog/how-nat-traversal-works/ |
| S-CN-02 | Tailscale：NAT traversal improvements pt.1 | 官方博客 | 2025-10 | B | https://tailscale.com/blog/nat-traversal-improvements-pt-1 |
| S-CN-03 | Tailscale：DERP servers | 官方文档 | — | B | https://tailscale.com/docs/reference/derp-servers |
| S-CN-04 | Tailscale：Connection types / Device connectivity | 官方文档 | — | B | https://tailscale.com/docs/reference/device-connectivity |
| S-CN-05 | DeepWiki：Tailscale endpoint discovery and NAT traversal（自动生成的源码概览） | 二手 | — | C | https://deepwiki.com/tailscale/tailscale/4.3-endpoint-discovery-and-nat-traversal |
| S-CN-06 | iroh：noq 发布 | 官方博客 | 2026 | B | https://www.iroh.computer/blog/noq-announcement |
| S-CN-07 | iroh 文档：Using QUIC | 官方文档 | 2026 | B | https://docs.iroh.computer/protocols/using-quic |
| S-CN-08 | iroh 1.0 讨论（lobste.rs，引述 n0） | 社区 | 2026-06 | C | https://lobste.rs/s/cslljn/iroh_1_0_dial_keys_not_ips |
| S-CN-09 | ZeroTier 协议文档（VL1/VL2） | 官方文档 | 1.x 时代 | B | https://docs.zerotier.com/protocol/ |
| S-CN-10 | ZeroTier Roots 文档（私有 moon 不再推荐） | 官方文档 | — | B | https://docs.zerotier.com/roots/ |
| S-CN-11 | ZeroTier 2.0 Status | 官方博客 | — | B | https://www.zerotier.com/?p=3023 |
| S-CN-12 | Nebula README | 官方文档 | 2026 | B | https://github.com/slackhq/nebula |
| S-CN-13 | RFC 10069：Multiple Paths for QUIC（待核对编号与日期） | 标准 | 2026-11 | B | https://www.rfc-editor.org/rfc/rfc10069.html |
| S-CN-14 | Trautwein 等，DCUtR 大规模测量（IMC '26） | 论文 | 2026 | A | https://arxiv.org/abs/2604.12484 |
| S-CN-15 | ProbeLab：Can libp2p punch through NATs? | 官方博客 | — | B | https://probelab.io/blog/can-libp2p-punch-through-nats/ |
| S-CN-16 | RFC 8445 ICE / RFC 8489 STUN / RFC 8656 TURN | 标准 | 2018–2020 | A | https://www.rfc-editor.org/rfc/rfc8445 |

## 平台

| 编号 | 资料 | 类型 | 日期 | 可信度 | 链接 |
|---|---|---|---|---|---|
| S-PL-01 | Apple 开发者论坛：NEPacketTunnelProvider 性能问题 | 社区（含 DTS 回复） | 2025 | C | https://developer.apple.com/forums/thread/807499 |
| S-PL-02 | Apple 开发者论坛：PacketTunnelProvider 与 utun 的区别 | 社区 | — | C | https://developer.apple.com/forums/thread/708310 |
| S-PL-03 | Apple：NEPacketTunnelProvider 文档 | 官方文档 | — | B | https://developer.apple.com/documentation/networkextension/nepackettunnelprovider |
| S-PL-04 | WireGuard for the NT Kernel | 官方 | — | B | https://git.zx2c4.com/wireguard-nt/about/ |
| S-PL-05 | OpenWrt 邮件列表：MT7988 加入 EIP-197 驱动 | 邮件列表 | 2025-02 | B | https://lists.openwrt.org/pipermail/openwrt-devel/2025-February/043773.html |
| S-PL-06 | BPI 论坛：MT7988 crypto-eip 驱动导致内核崩溃 | 社区 | 2026 | C | https://forum.banana-pi.org/t/crypto-eip-driver-crashed-the-kernel-on-mt7988a-bpi-r4/25998 |
| S-PL-07 | MediaTek OpenWrt feed：EIP-197 look-aside / inline 提交 | 源码 | 2025 | B | https://git01.mediatek.com/plugins/gitiles/openwrt/feeds/mtk-openwrt-feeds/+/2df22aabc191893be5304c9ec6095360db3ecd23 |

## 第二轮新增

| 编号 | 资料 | 类型 | 日期 | 可信度 | 链接 |
|---|---|---|---|---|---|
| S-R2-01 | NIST IR 8547（Final）页面与 PDF | 标准文件 | 2026-10-27 | A | https://csrc.nist.gov/pubs/ir/8547/final |
| S-R2-02 | Tailscale changelog（v1.106.3 / v1.106.4） | 官方 | 2026-12-02/03 | B | https://tailscale.com/changelog |
| S-R2-03 | tailscale/wireguard-go 分叉（fa9c992，混合握手实现） | 源码 | 2026-12-05 | A | https://github.com/tailscale/wireguard-go |
| S-R2-04 | Tailscale：Surpassing 10Gb/s over Tailscale | 官方博客 | 2023-04-13 | B | https://tailscale.com/blog/more-throughput |
| S-R2-05 | Tailscale：Userspace isn't slow, some kernel interfaces are! | 官方博客 | 2022-12-13 | B | https://tailscale.com/blog/throughput-improvements |
| S-R2-06 | RFC 10069 Managing Multiple Paths for a QUIC Connection | 标准 | 2026-11 | A | https://www.rfc-editor.org/info/rfc10069 |
| S-R2-07 | noq 源码（192aa48）与发布博文 | 源码/官方博客 | 2026-03-19 / 2026-12-09 | A/B | https://github.com/n0-computer/noq |
| S-R2-08 | draft-seemann-quic-nat-traversal | 草案（个人） | — | C | https://datatracker.ietf.org/doc/draft-seemann-quic-nat-traversal/ |
| S-R2-09 | Nebula 源码（de4321e）：混合曲线、Hybrid IX、握手分片与 FEC | 源码 | 2026-12-07 | A | https://github.com/slackhq/nebula |
| S-R2-10 | RFC 10073（复合签名 ML-DSA + Ed25519，Nebula 引用） | 标准（待核对标题） | 2026 | B | https://www.rfc-editor.org/info/rfc10073 |
| S-R2-11 | DefinedNet/noise（Nebula 使用的混合 Noise 库，含 PQ_RESEARCH.md，未读） | 源码 | 2026-12-03 | B | https://github.com/DefinedNet/noise |
| S-R2-12 | wireguard-go（b3bc704）、boringtun（6dcc889）源码 | 源码 | 2026 | A | 见 reference-implementations.md |
| S-R3-01 | Lafourcade, Mahmoud, Ruhault, Taleb：A Tale of Two Worlds, a Formal Story of WireGuard Hybridization（USENIX Security 2025） | 论文（全文已读，SN06） | 2025-08 | A | https://www.usenix.org/system/files/usenixsecurity25-lafourcade.pdf |
| S-R3-02 | Noise HFS 扩展规范（KEM 混合前向安全，revision 1，非官方） | 规范草稿 | 2018-11-17 | B | https://github.com/noiseprotocol/noise_hfs_spec |
| S-R3-03 | Post-Quantum Noise（RWC 2023 报告幻灯片；完整论文为 PQNoise，见 S-CR-10） | 报告 | 2023 | B | https://iacr.org/submit/files/slides/2023/rwc/rwc2023/52/slides.pdf |
| S-R3-04 | ePrint 2026/2480：经外部 TLS 1.3 控制通道为 WireGuard 分发 PSK（只读摘要） | 预印本 | 2026 | C | https://eprint.iacr.org/2026/2480 |
| S-R4-01 | Banana Pi 论坛：BPI-R4 crypto-eip inline 设置 IPsec 时内核崩溃（look-aside 模式被联发科禁用） | 社区 | 2026 | C | https://forum.banana-pi.org/t/solved-crypto-eip-driver-not-crypto-safexcel-crashed-the-kernel-on-mt7988a-bpi-r4/25998 |
| S-R4-02 | libaegis（Frank Denis），9cbf48a | 源码 | 2026-12-01 | A | https://github.com/aegis-aead/libaegis |

## 第五轮：短包 AES-GCM（SN07）

| 编号 | 资料 | 类型 | 日期 | 可信度 | 链接 |
|---|---|---|---|---|---|
| S-R5-01 | Linux 提交 b06affb1cb58：x86/aes-gcm VAES+AVX512（Eric Biggers），含与 Intel/OpenSSL 逐长度对比 | 源码提交 | 2024 | A | https://github.com/torvalds/linux/commit/b06affb1cb58 |
| S-R5-02 | Linux 提交 e6e758fa6443：重写 AES-NI GCM（Biggers） | 源码提交 | 2024 | A | https://github.com/torvalds/linux/commit/e6e758fa6443 |
| S-R5-03 | Linux 提交 fae3b96ba601：VAES+AVX2 GCM（Biggers） | 源码提交 | 2025 | A | https://github.com/torvalds/linux/commit/fae3b96ba601 |
| S-R5-04 | Gueron, Shemy：Two are better than one: Software optimizations for AES-GCM over short messages（仅摘要） | 论文 | — | B | https://cris.haifa.ac.il/en/publications/two-are-better-than-one-software-optimizations-for-aes-gcm-over-s/ |
| S-R5-05 | Intel：Fast Multi-buffer IPsec Implementations on Intel Architecture；intel-ipsec-mb README | 白皮书 / 源码 | 2012 / 2026 | A | https://www.intel.com/content/dam/www/public/us/en/documents/white-papers/fast-multi-buffer-ipsec-implementations-ia-processors-paper.pdf |
| S-R5-06 | Donenfeld：WireGuard Linux Kernel Integration Techniques（Netdev 2.2） | 论文 | 2017 | A | https://www.wireguard.com/papers/wireguard-netdev22.pdf |
| S-R5-07 | Borkmann 等：WireGuard and GRO? Improving WireGuard performance（LPC 2024） | 报告 | 2024 | B | https://lpc.events/event/18/contributions/1968/ |

## 第六轮：路径集合与快速恢复（SN08）

| 编号 | 资料 | 类型 | 日期 | 级别 | 链接 |
|---|---|---|---|---|---|
| S-R6-01 | RFC 10069 Managing Multiple Paths for a QUIC Connection | RFC | 2026-11 | A | https://www.rfc-editor.org/rfc/rfc10069.html |
| S-R6-02 | quicwg/multipath issue #293（备用路径与 PTO） | 讨论 | — | B | https://github.com/quicwg/multipath/issues/293 |
| S-R6-03 | RFC 9000 §10.3 Stateless Reset | RFC | 2021 | A | https://www.rfc-editor.org/rfc/rfc9000.txt |
| S-R6-04 | 3GPP TS 24.193（ATSSS stage 3）；ATSSS 模式的二手整理 | 规范 / 二手 | Rel-16/17 | B | https://www.3gpp.org/ftp/specs/PDF/2026-09/Rel-16/24_series/24193-g50.pdf |
| S-R6-05 | Apple：Use Multipath TCP to create backup connections for iOS；Paasch IETF 99 报告 | 官方文档 / 报告 | 2017– | A | https://support.apple.com/en-ke/101905 |
| S-R6-06 | Zheng 等：XLINK: QoE-Driven Multi-Path QUIC Transport in Large-scale Video Services（SIGCOMM 2021） | 论文 | 2021 | A | https://conferences.sigcomm.org/sigcomm/2021/files/papers/3452296.3472893.pdf |
| S-R6-07 | Holzinger 等：Reliable Virtual Private Networks with MASQUE（ANRW 2026） | 论文 | 2026 | A | https://www.net.in.tum.de/fileadmin/bibtex/publications/papers/holzinger-anrw2026.pdf |
| S-R6-08 | Pieska 等：Performance Impact of Nested Congestion Control on Transport-Layer Multipath Tunneling（Future Internet 16(7):233） | 论文 | 2024 | A | https://www.mdpi.com/1999-5903/16/7/233 |
| S-R6-09 | Krentz, Corici：Poster: Multipath Extensions for WireGuard（IFIP Networking 2021，只读到摘要） | 海报论文 | 2021 | B | https://dl.ifip.org/index.html/db/conf/networking/networking2021/1570719654.pdf |
| S-R6-10 | glorytun / engarde / OpenMPTCProuter README | 源码 | 2026 | B | https://github.com/angt/glorytun ；https://github.com/porech/engarde ；https://www.openmptcprouter.com/ |
| S-R6-11 | Peplink SpeedFusion（官网、论坛） | 厂商资料 | — | C | https://www.peplink.com/technology/speedfusion-vpn/ |
| S-R6-13 | RFC 8985 RACK-TLP | RFC | 2021 | A | https://www.rfc-editor.org/rfc/rfc8985.html |
| S-R6-14 | RFC 5880 BFD | RFC | 2010 | A | https://www.rfc-editor.org/rfc/rfc5880 |

## 内部资料

| 编号 | 资料 | 位置 |
|---|---|---|
| S-IN-01 | CustHub 源码与 README（版本 38，提交 d1e8b90） | `~/.win-clients/src/mesh`（真源，私有）；公开镜像 Zichao-xu/custhub |
| S-IN-02 | Xtrim（WgSense）源码 v48 | Zichao-xu/Xtrim |
| S-IN-03 | 代理选路内核研究（expect 内核、损失账本） | Zichao-xu/mihomo 分支 expect-shadow；`~/code/expect-ops` |
