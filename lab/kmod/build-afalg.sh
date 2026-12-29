# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
set -e
K=~/w/owb/build_dir/target-aarch64_cortex-a53_musl/linux-mediatek_filogic/linux-7.3.1
TC=$(ls -d ~/w/owb/staging_dir/toolchain-aarch64_cortex-a53_gcc-*_musl | head -1)
export STAGING_DIR=~/w/owb/staging_dir
D=~/w/axis-afalg; rm -rf $D; mkdir -p $D; cd $D; ls -la $HOME/w/owb/staging_dir/host/bin/pahole
cp $K/crypto/af_alg.c $K/crypto/algif_aead.c .
printf 'obj-m := af_alg.o algif_aead.o\n' > Kbuild
make -C $K M=$D PAHOLE=$HOME/w/owb/staging_dir/host/bin/pahole ARCH=arm64 CROSS_COMPILE=$TC/bin/aarch64-openwrt-linux-musl- -j$(nproc) modules 2>&1 | tail -15
$TC/bin/aarch64-openwrt-linux-musl-strip --strip-unneeded af_alg.ko algif_aead.ko
modinfo af_alg.ko algif_aead.ko | grep -E "vermagic|depends|^name"
ls -la *.ko; md5sum *.ko
