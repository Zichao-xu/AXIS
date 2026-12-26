# D003 握手 v1（实验版，可推翻）

- 日期：2026-12-10
- 状态：**消息组织已被 D005 取代**（两消息 + 时间戳 → KEM 先行三消息 + biscuit）。本文中的原语选择（X25519、ML-KEM-768、SHA3、AES-256-GCM）、版本号与 PSK 位置、报文头进入认证范围这几条当时仍然有效。**后续（2026-12-17 起）：X25519 和可选 PSK 已被 [D013](D013-one-wire-version.md) 取代**，现行协议见 [E047](../../spec/axis-e047.md)。原状态：实验性。先实现、实测，再定。与 D001（AES-256-GCM）配套。
- 依据：core-minimal.md §5 的收敛结论：混合前向保密和"版本号进握手记录"几乎无代价，签名不进握手；SN06（混合 WireGuard 的形式化结论）；E002（op 上各原语耗时）。

## 结论

两条消息，Noise IKpsk2（与 WireGuard 同构）加一个临时 ML-KEM-768。

1. **混合前向保密**：会话密钥同时依赖 X25519 临时 DH 和 ML-KEM-768 共享秘密。两者任一成立，"现在截获、将来解密"就无效。
2. **认证 v1 用经典方式**：静态 X25519，外加可选的 PSK（每对端一把 32 字节对称密钥，与 WireGuard 的 psk 同位置）。
   - 配了 PSK 时，认证不再单独依赖椭圆曲线。这回应 README 中"不让安全性单独依赖任何一条曲线"的要求，而且不增加报文大小。
   - 抗量子的公钥认证（静态 KEM）要分片，留给后续版本（C1/C3）。
3. **版本**：报文第 2 字节是版本号，协议名字符串里也带版本，并在握手一开始就混入链式密钥。每个版本只有一套算法，没有协商（A2）。
4. **原语**：
   - DH：X25519（fiat-crypto 域运算 + RFC 7748 阶梯）。
   - KEM：ML-KEM-768（mlkem-native v2.1.0）。
   - 哈希：SHA3-256，与 ML-KEM 共用一份 Keccak 实现。
   - KDF：HKDF（HMAC-SHA3-256）。
   - AEAD：AES-256-GCM，与数据面同一实现，握手里 nonce 固定为 0。
5. **DoS**：v1 先做 mac1（以响应方公钥派生的密钥对报文做 MAC，挡不知道公钥的扫描者）。cookie/mac2 字段先占位、填 0，负载保护留到下一步（H-HS-02：已知公钥的攻击者只能靠 cookie 挡）。
6. **防放大**：响应报文（1180 B）小于发起报文（1332 B）。

## 报文格式（小端）

发起（type 1），1332 字节：

| 偏移 | 长度 | 字段 |
|---|---|---|
| 0 | 1 | type = 1 |
| 1 | 1 | version = 1 |
| 2 | 2 | 保留，0 |
| 4 | 4 | sender_index |
| 8 | 32 | 发起方临时 X25519 公钥 |
| 40 | 1184 | 发起方临时 ML-KEM-768 公钥 |
| 1224 | 48 | AEAD(发起方静态公钥) |
| 1272 | 28 | AEAD(TAI64N 时间戳) |
| 1300 | 16 | mac1 |
| 1316 | 16 | mac2（v1 填 0） |

响应（type 2），1180 字节：

| 偏移 | 长度 | 字段 |
|---|---|---|
| 0 | 1 | type = 2 |
| 1 | 1 | version = 1 |
| 2 | 2 | 保留，0 |
| 4 | 4 | sender_index |
| 8 | 4 | receiver_index |
| 12 | 32 | 响应方临时 X25519 公钥 |
| 44 | 1088 | ML-KEM-768 密文（封装给发起方的临时公钥） |
| 1132 | 16 | AEAD(空) |
| 1148 | 16 | mac1 |
| 1164 | 16 | mac2（v1 填 0） |

加上 IPv4/UDP 头为 1360 / 1208 字节，IPv6 为 1380 / 1228。E006 测得的家宽路径 MTU 1492 放得下。**发起报文超过 IPv6 最小 MTU（1280）**，这是选 768 而不选 512 的代价，由 H-CR-06 的多路径实测决定是否改。版本号让这个选择以后可以改。

## 派生（记号同 WireGuard 论文）

- 常量：
  - CONSTRUCTION = "AXIS v1 Noise_IKpsk2+MLKEM768_25519_AESGCM_SHA3"
  - IDENTIFIER = "AXIS v1 handshake"
- 初始化：
  - C = HASH(CONSTRUCTION)
  - H = HASH(HASH(C ‖ IDENTIFIER) ‖ S_r^pub)

发起方：
```
H = HASH(H ‖ msg[0..8))                  # 报文头（类型、版本、发送编号）进记录
C = KDF1(C, E_i^pub);  H = HASH(H ‖ E_i^pub)
H = HASH(H ‖ EK_i)                       # 临时 KEM 公钥进记录
(C, k) = KDF2(C, DH(E_i^priv, S_r^pub))
static = AEAD(k, 0, S_i^pub, H);          H = HASH(H ‖ static)
(C, k) = KDF2(C, DH(S_i^priv, S_r^pub))
ts = AEAD(k, 0, TAI64N(), H);             H = HASH(H ‖ ts)
```
响应方：
```
H = HASH(H ‖ msg[0..12))                 # 报文头（含双方编号）进记录
C = KDF1(C, E_r^pub);  H = HASH(H ‖ E_r^pub)
C = KDF1(C, DH(E_r^priv, E_i^pub))
C = KDF1(C, DH(E_r^priv, S_i^pub))
(ct, ss) = Encaps(EK_i);  H = HASH(H ‖ ct);  C = KDF1(C, ss)   # KEM 秘密混入
(C, τ, k) = KDF3(C, PSK);  H = HASH(H ‖ τ)                       # 无 PSK 时 PSK = 0^32
empty = AEAD(k, 0, ε, H);                 H = HASH(H ‖ empty)
```
传输密钥：(T_i→r, T_r→i) = KDF2(C, ε)。数据面计数器从 0 开始（替代静态密钥版的"墙钟起点"）。

- mac1 = HMAC-SHA3-256(HASH("mac1----" ‖ S_r^pub), 报文[0..mac1))，截取 16 字节。
- 响应报文的 mac1 用发起方的公钥派生。
- 响应方处理顺序：长度/类型/版本 → mac1 →（v2：负载高时要求 mac2/cookie）→ 解密身份 → 时间戳必须大于该对端上次的值（防发起报文重放）→ 生成响应。

与 WireGuard 的差异（除 KEM 外）：报文头进入握手记录。WireGuard 的编号字段只受 mac1 保护，而 mac1 用的是公开信息，任何人都能重算，因此可以被篡改而不被察觉（后果只是通信失败）。AXIS 把报文头并进记录，编号和版本字节都被认证。这是 test_hs 的篡改测试发现的。

## 刻意不做（v1）
- cookie 回复、负载判定（下一步）。
- 身份隐藏（SN06：与 DoS 顺序冲突，场景价值低）。
- 抗量子公钥认证（要分片，C1）。
- 会话状态机和定时器（换钥、保活、三个密钥槽）放在握手之后单独做（C5）。

## 推翻条件
- H-CR-06 实测发现超过 1280 的 UDP 在目标路径上明显丢包 → 改 ML-KEM-512，或做握手分片。
- 形式化模型（C7）发现 KEM 混入位置有问题 → 按模型改。
