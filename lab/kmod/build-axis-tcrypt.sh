# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
set -e
K=~/w/owb/build_dir/target-aarch64_cortex-a53_musl/linux-mediatek_filogic/linux-7.3.1
TC=$(ls -d ~/w/owb/staging_dir/toolchain-aarch64_cortex-a53_gcc-*_musl | head -1)
export STAGING_DIR=~/w/owb/staging_dir
D=~/w/axis-tcrypt; rm -rf $D; mkdir -p $D; cd $D
cp $K/crypto/tcrypt.c axis_tcrypt.c
python3 - <<'PY'
p='axis_tcrypt.c'; s=open(p).read()
anchor='\tcase 211:\n'
add='''\tcase 9211: /* AXIS E008: AES-256-GCM, one request in flight, driver chosen by drv= */
\t\ttest_aead_speed(drv, ENCRYPT, sec, NULL, 0, 16, 8, speed_template_32);
\t\ttest_aead_speed(drv, DECRYPT, sec, NULL, 0, 16, 8, speed_template_32);
\t\tbreak;

\tcase 9215: /* AXIS E008: AES-256-GCM, num_mb requests in flight */
\t\ttest_mb_aead_speed(drv, ENCRYPT, sec, NULL, 0, 16, 8, speed_template_32, num_mb);
\t\ttest_mb_aead_speed(drv, DECRYPT, sec, NULL, 0, 16, 8, speed_template_32, num_mb);
\t\tbreak;

'''
assert anchor in s; s=s.replace(anchor, add+anchor,1)
pa='module_param(alg, charp, 0);'
assert pa in s
s=s.replace(pa, pa+'\nstatic char *drv = "gcm(aes)";\nmodule_param(drv, charp, 0);',1)
# drv must be declared before do_test uses it: declare near top instead
s=s.replace('\nstatic char *drv = "gcm(aes)";\nmodule_param(drv, charp, 0);','\nmodule_param(drv, charp, 0);',1)
s=s.replace('#include "tcrypt.h"','#include "tcrypt.h"\nstatic char *drv = "gcm(aes)";',1)
open(p,'w').write(s)
PY
printf 'obj-m := axis_tcrypt.o\nccflags-y := -I$(srctree)/crypto\n' > Kbuild
make -C $K M=$D PAHOLE=$HOME/w/owb/staging_dir/host/bin/pahole ARCH=arm64 CROSS_COMPILE=$TC/bin/aarch64-openwrt-linux-musl- -j$(nproc) modules 2>&1 | grep -E "error|warning|LD \[M\]" | head
$TC/bin/aarch64-openwrt-linux-musl-strip --strip-unneeded axis_tcrypt.ko
modinfo axis_tcrypt.ko | grep -E "vermagic|depends|parm:.*drv"
md5sum axis_tcrypt.ko
