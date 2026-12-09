# E001 Apple M3 Pro：AEAD、X25519、ML-KEM 单核速度

- 日期：2026-12-10
- 机器：Apple M3 Pro（MacBook），macOS（Darwin 27.2）
- 软件：OpenSSL 4.1.1（Homebrew，2026-12-01）
- 性质：**初步、单次、单核**的库级基准，不含 I/O、不代表隧道吞吐；用于确定量级，不用于下结论。

## CPU 特性

```
sysctl hw.optional.arm.FEAT_AES      → 1
sysctl hw.optional.arm.FEAT_PMULL    → 1
sysctl hw.optional.arm.FEAT_SHA256   → 1
sysctl hw.optional.arm.FEAT_SHA3     → 1
sysctl hw.optional.arm.FEAT_SHA512   → 1
```

## 命令

```
openssl speed -evp aes-256-gcm       -seconds 2 -bytes 1420
openssl speed -evp aes-128-gcm       -seconds 2 -bytes 1420
openssl speed -evp chacha20-poly1305 -seconds 2 -bytes 1420
openssl speed -evp aes-256-gcm       -seconds 2 -bytes 64
openssl speed -evp chacha20-poly1305 -seconds 2 -bytes 64
openssl speed -seconds 2 ecdhx25519
openssl speed -seconds 2 ML-KEM-768
```

## 原始输出（单位：千字节/秒，或次/秒）

```
AES-256-GCM        (1420 B)  5490845.35k
AES-128-GCM        (1420 B)  6162407.54k
ChaCha20-Poly1305  (1420 B)  1875271.27k
AES-256-GCM        (64 B)     650926.99k
ChaCha20-Poly1305  (64 B)     784053.74k
X25519 ECDH                   41605.5 op/s
ML-KEM-768  keygen 39906.0/s  encaps 58616.1/s  decaps 37756.5/s
```

## 解读（【实测】+【推断】）

1. 1420 字节包：AES-256-GCM ≈ 5.49 GB/s，ChaCha20-Poly1305 ≈ 1.88 GB/s，前者约 2.9 倍。
2. 64 字节包：ChaCha20-Poly1305 略快（0.78 vs 0.65 GB/s）。小包下 GCM 的固定开销（GHASH 初始化、尾块）占比更高。
3. ML-KEM-768 的封装、解封装与 X25519 同一数量级（每次几十微秒）；后量子握手的 CPU 成本不是问题，体积才是（见 03 章 §2.1）。
4. 单核加密能力远超常见链路速率，**在此平台上加密不是隧道瓶颈**（支持 H-DP-01 的方向，但未验证 I/O 部分）。

## 局限与后续

- 只测了一台机器；目标平台还缺 op（MT7988）、x86 Windows、低端路由器、手机。
- OpenSSL 的实现不一定等于我们最终采用的实现（mbedTLS、内核、自写汇编性能可能不同）。
- 未测功耗。能耗才可能是 AES 在移动端的主要收益（H-CR-02）。
