# E002 op 路由器（MT7988A / Cortex-A73）：AEAD、X25519、ML-KEM、ML-DSA 单核速度

- 日期：2026-12-10
- 机器：op（Banana Pi BPI-R4，MediaTek MT7988A，4 × Cortex-A73，CPU part 0xd09，4 GB 内存），内核 7.3.1
- 软件：OpenSSL 3.5.9（系统自带）
- 方式：受控、非破坏：`nice -n 19`，每项 1 秒，单核，总计约 15 秒；测前测后负载 0.21 → 0.38，无可见影响
- CPU 特性（/proc/cpuinfo）：`fp asimd evtstrm aes pmull sha1 sha2 crc32 cpuid`（有 AES、PMULL；**无 SHA3、SHA512 指令**）
- 已加载：`wireguard`、`libchacha20poly1305`、`crypto_safexcel`（EIP-197，注册了 `safexcel-rfc4106-gcm-aes` 等，优先级 300）

## 原始输出

```
1420 AES-256-GCM        637571.34k
1420 AES-128-GCM        654561.35k
1420 ChaCha20-Poly1305  229277.84k
64   AES-256-GCM         70631.87k
64   AES-128-GCM         71693.33k
64   ChaCha20-Poly1305  114240.32k
X25519 ECDH             3008.0 op/s
ML-KEM-768   keygen 3597.9/s  encaps 4067.4/s  decaps 2694.9/s
ML-DSA-65    keygen 1036.4/s  sign 164.9/s     verify 976.4/s
Ed25519      sign 5982.3/s    verify 2613.4/s
```

## 解读

1. 【实测】1420 字节：AES-256-GCM ≈ 638 MB/s（约 5.1 Gb/s 单核），ChaCha20-Poly1305 ≈ 229 MB/s（约 1.8 Gb/s 单核），AES 约 2.8 倍。与 E001（M3 Pro，2.9 倍）一致。
2. 【实测】64 字节：ChaCha20-Poly1305 ≈ 114 MB/s，AES-256-GCM ≈ 71 MB/s，**ChaCha 快约 1.6 倍**。小包上 GCM 的固定开销明显。
3. 【实测】ML-KEM-768 封装、解封装与 X25519 同量级（每次约 0.25–0.37 ms）。
4. 【实测】**ML-DSA-65 签名约 6 ms/次（每核约 165 次/秒），是 Ed25519 的约 36 倍慢**；验证约 1 ms。
5. 【推断】若握手中每次都要 ML-DSA 签名，路由器的握手承受能力会被签名限制在每核每秒百余次量级，这对 DoS 防护不利。签名更适合只出现在**离线签发的证书**上（验签便宜得多），握手本身用 KEM 完成认证（见 source-notes/SN05 Nebula 的做法）。
6. 【推断】safexcel 驱动注册的是 IPsec（rfc4106）形式的 AES-GCM，对自定义隧道协议需要经内核加密 API 异步调用，是否划算未测（小包可能更差）。

## 关联

- 支持 H-CR-01（大包）；对小包则相反，已在 hypotheses.md 中拆分。
- 新增 H-CR-05（签名成本限制握手速率）。
