# lab/：实验性实现（可丢弃）

The build, local tests and CI use no lab code. The [x86 throughput fixture](../core/tests/bench_x86.c) lives with the engine tests. Use `make check` at the repository root for the project checks.

这里的代码只为回答 `docs/kb/` 里的具体问题，不是 AXIS 的正式代码结构。每个子目录对应知识库里的实验编号。

| 目录 | 实验 | 内容 |
|---|---|---|
| `kmod/` | E008 | 在 op 现役内核树里外部构建测试模块：AF_ALG 两个模块、带 drv= 参数的 tcrypt；run_tc.sh 在 op 上跑并记录 CPU 与中断 |
| `dpbench/` | E007、E009 | 数据面流水线微基准；E009 加了自写交错 AES-GCM（ilv_gcm.c）与直接调用 OpenSSL 汇编内核（osslk_gcm.c、ossl-asm/）：AEAD（OpenSSL AES-256-GCM / ChaCha20-Poly1305、libaegis AEGIS-256 系列、最小 AArch64 AES-GCM）× 包长 × 批大小 × 线程数；重放窗口加锁粒度 |

构建：`make -C lab/dpbench dpbench`（macOS，Homebrew openssl@3）；`make -C lab/dpbench dpbench-op`（op：zig 交叉编译到 aarch64-linux-musl，运行时用路由器自带 libcrypto）。扫描：`lab/dpbench/sweep.sh ./dpbench "1 2 4 8"`。
