# x86-64 AEAD by direct call: one throughput check

`bench.c` seals one packet per call (16-byte AD) through `axis_aead`, single thread. Run 2026-12-12 on a Ryzen 9 7945HX (Zen 4, WSL2) against OpenSSL 3.0.13 EVP; for tiers 1 and 2, EVP was held to the same instructions with `OPENSSL_ia32cap` (`:~0x60000000000` without VAES/VPCLMULQDQ, plus `~0x1040000000000000` without AVX/MOVBE).

| Tier | 64 B | 1420 B | 8192 B | EVP at the same tier (64 / 1420 / 8192) |
|---|---|---|---|---|
| 3 VAES/AVX-512 | 44.8 ns, 11.4 Gb/s | 158 ns, 71.7 Gb/s | 565 ns, 116 Gb/s | 118 ns / 236 ns / 647 ns |
| 2 AVX stitched | 58.8 ns, 8.7 Gb/s | 295 ns, 38.5 Gb/s | 1269 ns, 51.7 Gb/s | 140 ns / 363 ns / 1332 ns |
| 1 AES-NI/CLMUL | 58.3 ns, 8.8 Gb/s | 321 ns, 35.4 Gb/s | 1469 ns, 44.6 Gb/s | 131 ns / 374 ns / 1566 ns |

Every tier is faster than EVP at the same tier: 2.2-2.6x for small packets (EVP's per-call cost, E007), 16-49% at 1420 bytes, 5-14% at 8 KB. A GitHub runner (Xeon 6975P) shows the same order. Correctness: each tier matches OpenSSL EVP for 0..9000 bytes and the protocol vectors (`.github/workflows/x86-tiers.yml`).

## AArch64: 8-way EOR3 kernel (Apple M3 Pro)

| Kernel | 64 B | 1420 B | 8192 B |
|---|---|---|---|
| 4-way | 27-30 ns, 18 Gb/s | 224 ns, 50.8 Gb/s | 1120 ns, 58.5 Gb/s |
| 8-way EOR3 from 256 B | same (not used) | 199-206 ns, 55-57 Gb/s | 963 ns, 68 Gb/s |

Crossover (whole-block bytes, 4-way vs 8-way): 128 B 37 vs 43 ns, 192 B 45 vs 50, 256 B 53 vs 52, 384 B 73 vs 65. The BPI-R4's Cortex-A73 has no SHA3 and keeps the 4-way kernel.
