// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only
// Measurement only (D009): AXIS's AES-256-GCM (core aead, as the module calls it: one SIMD
// section per call) against the kernel's ChaCha20-Poly1305 library that WireGuard uses, in
// the same kernel and context. Prints ns per packet; load, read dmesg, unload.
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/ktime.h>
#include <linux/random.h>
#include <crypto/chacha20poly1305.h>
#include <asm/simd.h>
#include <asm/cpufeature.h>
#include "axis/aead.h"

static const unsigned sizes[] = { 64, 256, 1420, 65536 };

static noinline void axis_seal1(axis_aead *a, u64 n, u8 *buf, unsigned len) {
    scoped_ksimd() axis_aead_seal(a, n, buf, 16, buf + 16, buf + 16, len, buf + 16 + len);
}
static noinline int axis_open1(axis_aead *a, u64 n, u8 *buf, unsigned len) {
    int r;
    scoped_ksimd() r = axis_aead_open(a, n, buf, 16, buf + 16, buf + 16, len, buf + 16 + len);
    return r;
}

static int __init cb_init(void) {
    u8 key[32], *buf = kmalloc(65536 + 64, GFP_KERNEL);
    axis_aead *a = kmalloc(sizeof *a, GFP_KERNEL);
    if (!buf || !a) return -ENOMEM;
    get_random_bytes(key, 32);
    get_random_bytes(buf, 65536 + 64);
    axis_aead_setup();
    scoped_ksimd() axis_aead_init(a, key);
    pr_info("cbench: aes %s\n", axis_aead_impl());
    for (int i = 0; i < ARRAY_SIZE(sizes); i++) {
        unsigned len = sizes[i], iters = len >= 65536 ? 2000 : 200000;
        u64 t0, ae, ad, ce, cd;
        int bad = 0;
        t0 = ktime_get_ns();
        for (unsigned j = 0; j < iters; j++) axis_seal1(a, j, buf, len);
        ae = ktime_get_ns() - t0;
        axis_seal1(a, 7, buf, len);
        t0 = ktime_get_ns();
        for (unsigned j = 0; j < iters; j++)
            if (axis_open1(a, 7, buf, len)) bad = 1;
            else axis_seal1(a, 7, buf, len);
        ad = ktime_get_ns() - t0;
        t0 = ktime_get_ns();
        for (unsigned j = 0; j < iters; j++) chacha20poly1305_encrypt(buf + 16, buf + 16, len, buf, 16, j, key);
        ce = ktime_get_ns() - t0;
        chacha20poly1305_encrypt(buf + 16, buf + 16, len, buf, 16, 7, key);
        t0 = ktime_get_ns();
        for (unsigned j = 0; j < iters; j++)
            if (!chacha20poly1305_decrypt(buf + 16, buf + 16, len + 16, buf, 16, 7, key)) bad = 1;
            else chacha20poly1305_encrypt(buf + 16, buf + 16, len, buf, 16, 7, key);
        cd = ktime_get_ns() - t0;
        // decrypt loops re-seal after each successful open (open is in place), so they time open + seal;
        // the open alone is that minus the seal time measured above
        pr_info("cbench: %5u B  aes-gcm seal %6llu ns open %6llu ns | chacha20poly1305 seal %6llu ns open %6llu ns%s\n",
                len, ae / iters, ad / iters - ae / iters, ce / iters, cd / iters - ce / iters, bad ? " (BAD)" : "");
    }
    kfree(buf);
    kfree_sensitive(a);
    return -EAGAIN; // nothing to keep loaded
}
module_init(cb_init);
MODULE_LICENSE("GPL");
