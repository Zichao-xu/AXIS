// Minimal stand-in for BoringSSL's <openssl/asm_base.h>, for its generated x86-64 assembly.
#ifndef AXIS_ASM_BASE_H
#define AXIS_ASM_BASE_H
#if defined(__x86_64__)
#define OPENSSL_X86_64
#endif
#if defined(__ELF__)
.pushsection .note.GNU-stack, "", %progbits
.popsection
#endif
#if defined(__CET__)
#include <cet.h>
#else
#define _CET_ENDBR
#endif
#endif
