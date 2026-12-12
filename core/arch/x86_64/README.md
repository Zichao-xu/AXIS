# arch/x86_64: AES-256-GCM assembly (generated; do not edit)

Source: OpenSSL 3.5.10 perlasm (tag `openssl-3.5.10`, tarball SHA-256 `809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03`):

| Generator | Output | Used for |
|---|---|---|
| `crypto/aes/asm/aesni-x86_64.pl` | `aesni-x86_64-{elf,macosx}.S` | key schedule, single blocks, CTR (all tiers) |
| `crypto/modes/asm/ghash-x86_64.pl` | `ghash-x86_64-*.S` | GHASH with PCLMULQDQ (tier 1) and AVX (tier 2) |
| `crypto/modes/asm/aesni-gcm-x86_64.pl` | `aesni-gcm-x86_64-*.S` | stitched AES-CTR + GHASH, AVX + MOVBE (tier 2) |
| `crypto/modes/asm/aes-gcm-avx512.pl` with [`aes-gcm-avx512-256only.patch`](aes-gcm-avx512-256only.patch) | `aes-gcm-avx512-*.S` | VAES + VPCLMULQDQ on AVX-512 (tier 3), 256-bit keys only |

The patch keeps only the 256-bit key code (AXIS uses no other key size): the upstream generator unrolls every path for 128-, 192- and 256-bit keys, which tripled the file (136k lines, 750 KB of code) for nothing. With another key size the functions return without output.

Generate with `CC=clang perl -I crypto/perlasm <generator>.pl elf|macosx <out>.S`, then prefix every global symbol with `axis_` (one Perl substitution over the `.globl` names and `OPENSSL_ia32cap_P`), so a program can link AXIS and OpenSSL together, and append `.section .note.GNU-stack,"",@progbits` to the ELF files (non-executable stack; OpenSSL passes this as an assembler flag instead). License: Apache-2.0.

Windows (D010): `*-win.asm` in NASM syntax. The OpenSSL three from the same generators and tarball with flavour `nasm`; the BoringSSL two are BoringSSL's own `gen/bcm/aes-gcm-{avx2,avx512}-x86_64-win.asm`, taken from the revision whose `-linux.S` files are byte-identical to the `-bssl-elf.S` files here. Every `global` name and `OPENSSL_ia32cap_P` get the `axis_` prefix (whole-word Perl substitution). Assembled with `nasm -f win64` by `platform/windows/kmod/axis.vcxproj`.

`src/aead_x86_64.c` picks the tier once from CPUID and the OS-enabled register state, fills `axis_OPENSSL_ia32cap_P` the way OpenSSL does for the words the assembly reads, and handles the nonce, AAD, partial blocks, length block, and tag itself. The calling conventions are OpenSSL-internal: after updating the source version, run `make linux-x86` and the x86 tier tests (`.github/workflows/x86-tiers.yml`).
