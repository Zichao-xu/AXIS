# ossl-asm：OpenSSL 3.5.0 的 AArch64 汇编（生成物）

由 OpenSSL 官方 perlasm 生成（`perl <x>.pl linux64 <out>.S`），源文件来自 tag openssl-3.5.0：
`crypto/modes/asm/aes-gcm-armv8_64.pl`、`crypto/modes/asm/ghashv8-armx.pl`、`crypto/aes/asm/aesv8-armx.pl`；`arm_arch.h` 原样。
许可：Apache-2.0（OpenSSL）。仅供 E009 实验：在 op 上绕开 EVP、直接调用汇编内核。
