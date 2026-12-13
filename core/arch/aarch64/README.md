# arch/aarch64：AES-256-GCM 汇编内核（生成物，勿手改）

来源：OpenSSL 3.5.10 官方 perlasm（tag `openssl-3.5.10`；2026-12-12 从 3.5.0 重新生成，汇编内容未变）：
- `crypto/modes/asm/aes-gcm-armv8_64.pl` → `aes-gcm-armv8_64-{linux64,ios64}.S`（整块 AES-CTR + GHASH 交错内核）
- `crypto/modes/asm/aes-gcm-armv8-unroll8_64.pl` → `aes-gcm-armv8-unroll8_64-*.S`（8 路 + EOR3 内核，需 SHA3 扩展；整块 ≥ 256 字节时使用，见 `src/aead_aarch64.c` 开头）
- `crypto/modes/asm/ghashv8-armx.pl` → `ghashv8-armx-*.S`（`gcm_init_v8` / `gcm_ghash_v8`）
- `crypto/aes/asm/aesv8-armx.pl` → `aesv8-armx-*.S`（`aes_v8_set_encrypt_key` / `aes_v8_encrypt`）
- `arm_arch.h` 原样

生成：`perl <x>.pl linux64|ios64|win64 <out>.S`。许可：Apache-2.0。

Windows ARM64（D012）：同一 tarball（SHA-256 `809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03`）的 `win64` 风格输出存为 `*-win64.S`：GNU 语法、COFF，需预处理（`arm_arch.h`），由 LLVM clang `--target=aarch64-pc-windows-msvc` 汇编（`platform/windows/kmod/axis.vcxproj`），用户态服务由 zig 汇编（`make win-arm64`）。

AXIS 只用其中的整块内核；每包的随机数、AAD、尾块、长度块、标签与校验由 `src/aead_aarch64.c` 自己处理（E009：绕开 EVP 后 op 上小包 2.5 倍、大包 +23%）。内核的调用约定是 OpenSSL 内部约定（Xi 后接 H 与 H 幂表、长度以比特计、只处理整块），升级来源版本时必须重跑 `tests/` 的对照测试。

生成后在 `*-linux64.S` 末尾追加 `.section .note.GNU-stack,"",%progbits`（栈不可执行；OpenSSL 用汇编器参数实现，这里直接写进文件）。
