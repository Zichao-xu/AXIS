# E005 没有 AES 硬件指令时，AES-GCM 与 ChaCha20-Poly1305 各掉多少

- 日期：2026-12-10
- 目的：判断"固定只用 AES-256-GCM"在没有 ARMv8 加密扩展的设备（如树莓派 4、低端 ARM、MIPS 路由器）上的代价。没有这类真机，用 `OPENSSL_armcap=0` 关掉 OpenSSL 对 NEON/AES/PMULL 的使用来近似。
- 机器：
  - Mac M3 Pro，OpenSSL 4.1.1（Homebrew），当时负载约 4（有其他任务在跑，绝对值偏低，只看比例）
  - op（MT7988A，Cortex-A73），OpenSSL 3.5.9，`nice -n 19`，约 10 秒，负载 0.69 → 0.97
- 方式：`openssl speed -seconds 1 -bytes {1420,64} -evp {aes-256-gcm,chacha20-poly1305}`，各跑默认与 `OPENSSL_armcap=0` 两次。脚本见下。

## 原始输出（单位：千字节/秒）

```
== Mac M3 Pro
cap=default 1420 AES-256-GCM        4981529.25k
cap=default 64   AES-256-GCM         606328.51k
cap=default 1420 ChaCha20-Poly1305  1716734.56k
cap=default 64   ChaCha20-Poly1305   720084.29k
cap=0       1420 AES-256-GCM         170334.68k
cap=0       64   AES-256-GCM         107731.46k
cap=0       1420 ChaCha20-Poly1305   683366.48k
cap=0       64   ChaCha20-Poly1305   717610.43k
== op (Cortex-A73)
cap=default 1420 AES-256-GCM         578799.32k
cap=default 64   AES-256-GCM          71061.36k
cap=default 1420 ChaCha20-Poly1305   233573.90k
cap=default 64   ChaCha20-Poly1305   114784.26k
cap=0       1420 AES-256-GCM          34939.17k
cap=0       64   AES-256-GCM          20545.70k
cap=0       1420 ChaCha20-Poly1305   133882.82k
cap=0       64   ChaCha20-Poly1305   114077.41k
```

## 解读

| 平台（1420 字节） | AES-GCM 有指令 | AES-GCM 无指令 | ChaCha 有 NEON | ChaCha 无 NEON |
|---|---|---|---|---|
| op A73 | 579 MB/s | **35 MB/s（掉到 1/16）** | 234 MB/s | 134 MB/s（掉到 0.57） |
| M3 Pro | 4.98 GB/s | **170 MB/s（掉到 1/29）** | 1.72 GB/s | 683 MB/s（掉到 0.40） |

1. 【实测】失去 AES/PMULL 指令后，AES-256-GCM 的大包速度掉一个多数量级；ChaCha20-Poly1305 只掉到四到六成。**无指令时 ChaCha 是 AES-GCM 的 3.8–4 倍。**
2. 【实测】有指令时 AES 是 ChaCha 的 2.5–2.9 倍（与 E001/E002 一致）。所以两种"固定单一算法"的代价不对称：固定 ChaCha 在好硬件上损失约 2.5 倍；固定 AES 在无指令硬件上损失约 4 倍，且绝对值跌到 35 MB/s（约 280 Mb/s 单核），已低于家用宽带。
3. 【实测】64 字节小包：ChaCha 基本不受影响（op 115→114，Mac 720→718），说明小包路径本来就没用到向量化；AES-GCM 无指令时小包也掉 3.5 倍。
4. 【推断】`OPENSSL_armcap=0` 是近似：真实的无加密扩展 ARM（如 Cortex-A72/A53 无 crypto 选项的型号）微架构不同，但比例应同量级。MIPS（如 MT7621）没有可比的向量单元，两者都会更慢，比例未测。
5. 【推断】这把"AEAD 选哪个"从性能偏好变成了**部署面问题**：只要目标设备里存在无 AES 指令的一类（02 章硬件表中的老 MIPS / 低端 ARMv7；树莓派 4 的 BCM2711 据社区普遍说法未带 ARMv8 加密扩展，【他人结论，待补一手来源】），"只用 AES-GCM"就会在那一类上成为瓶颈。见 core-minimal.md 的 C2。

## 脚本

```sh
uptime
for cap in default 0; do
  for alg in aes-256-gcm chacha20-poly1305; do
    if [ $cap = default ]; then
      out=$(nice -n 19 openssl speed -seconds 1 -bytes 1420 -evp $alg 2>/dev/null | tail -1)
      out64=$(nice -n 19 openssl speed -seconds 1 -bytes 64 -evp $alg 2>/dev/null | tail -1)
    else
      out=$(OPENSSL_armcap=0 nice -n 19 openssl speed -seconds 1 -bytes 1420 -evp $alg 2>/dev/null | tail -1)
      out64=$(OPENSSL_armcap=0 nice -n 19 openssl speed -seconds 1 -bytes 64 -evp $alg 2>/dev/null | tail -1)
    fi
    echo "cap=$cap 1420 $out"; echo "cap=$cap 64   $out64"
  done
done
uptime
```

## 关联

- 新增 H-CR-07（固定 AES 的部署面风险）。
- 修正 H-CR-01 的适用条件：只在有 AES/PMULL 指令的平台成立。
