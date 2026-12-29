# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
set -e
W=/root/axislive; M=https://dl-cdn.alpinelinux.org/alpine
cd $W
REL=$(curl -fs $M/latest-stable/releases/x86_64/latest-releases.yaml | awk '/branch:/{print $2; exit}'); echo "alpine $REL"
P=$(curl -fs $M/$REL/main/x86_64/ | grep -o 'apk-tools-static-[^"]*\.apk' | head -1)
[ -x apk.static ] || { curl -fs $M/$REL/main/x86_64/$P | tar xz sbin/apk.static 2>/dev/null; mv sbin/apk.static . ; rmdir sbin; }
APK="./apk.static -X $M/$REL/main -X $M/$REL/community -U --allow-untrusted --no-progress -q"
if [ ! -e .boot-ok ]; then
rm -rf R B K; mkdir -p R B K
$APK --root R --initdb add alpine-baselayout busybox busybox-binsh musl kmod iproute2 ethtool iperf3 libcrypto3
$APK --root B --initdb add busybox busybox-binsh build-base openssl-dev linux-headers systemd-efistub
$APK --root K --initdb --no-scripts add linux-lts
touch .boot-ok; fi
for x in R B; do chroot $x /bin/busybox --install -s; done
KV=$(ls K/lib/modules); echo "kernel $KV"
# build our binaries in B
rm -rf B/src; mkdir B/src; tar xzf src.tgz -C B/src
cp /etc/resolv.conf B/etc/ 2>/dev/null || true
chroot B /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin /bin/sh -c 'cd /src/core && make -s linux-x86 OUT=build CC=gcc && make -s linux-x86 OUT=build64 CC=gcc CFLAGS="-O2 -DAXIS_REPLAY_BITS=65536" && make -s linux-x86 OUT=buildrj2 CC=gcc CFLAGS="-O2 -DAXIS_REPLAY_BITS=65536 -DRJ=2" && cd /src/lab/mcbench && gcc -O2 -D_GNU_SOURCE -pthread -o udpbench udpbench.c && gcc -O2 -D_GNU_SOURCE -pthread -o handoff handoff.c'
mkdir -p R/opt/axis
for b in build build64 buildrj2; do mkdir -p R/opt/axis/$b; cp B/src/core/$b/x86/axis-mt R/opt/axis/$b/; done
cp B/src/lab/mcbench/udpbench B/src/lab/mcbench/handoff bench.sh R/opt/axis/
# modules: only what the lab needs, with dependencies
rm -rf R/lib/modules; mkdir -p R/lib/modules; cp -a K/lib/modules/$KV R/lib/modules/; rm -f R/lib/modules/$KV/vmlinuz
CH="chroot R /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin"
$CH depmod $KV
keep=$(for m in nvme vfat nls_cp437 nls_iso8859_1 veth tun sp5100_tco; do $CH modprobe -S $KV --show-depends $m 2>/dev/null; done | awk '$1=="insmod"{print $2}' | sort -u)
echo "$keep" > keep.txt
find R/lib/modules/$KV/kernel -name '*.ko*' | while read f; do grep -qx "${f#R}" keep.txt || rm -f "$f"; done
find R/lib/modules/$KV/kernel -type d -empty -delete
$CH depmod $KV; echo "modules kept: $(wc -l < keep.txt)"; cat keep.txt
cp init R/init; chmod +x R/init
rm -rf R/var/cache/apk/* R/usr/share/man R/usr/share/doc R/usr/lib/python3*/test R/usr/include
( cd R && find . | cpio -o -H newc --quiet | xz -9 --check=crc32 ) > initrd.xz
cp K/boot/vmlinuz-lts vmlinuz
STUB=$(ls B/usr/lib/systemd/boot/efi/linux*x64.efi.stub | head -1)
printf 'panic=10 console=tty0 loglevel=4' > cmdline
printf 'NAME="AXIS lab"\nID=axislab\n' > osrel
python3 - "$STUB" <<'PY'
import subprocess, sys
stub = sys.argv[1]
out = subprocess.run(['objdump', '-h', '-p', stub], capture_output=True, text=True).stdout
align = int([l.split()[1] for l in out.splitlines() if l.startswith('SectionAlignment')][0], 16)
end = 0
for l in out.splitlines():
    f = l.split()
    if len(f) == 7 and f[0].isdigit(): end = max(end, int(f[2], 16) + int(f[3], 16))
import os
off = lambda x: (x + align - 1) // align * align
secs = [('.osrel', 'osrel'), ('.cmdline', 'cmdline'), ('.linux', 'vmlinuz'), ('.initrd', 'initrd.xz')]
a = []; o = off(end + 0x10000)
for name, f in secs:
    a += ['--add-section', f'{name}={f}', '--change-section-vma', f'{name}={o:#x}']
    o = off(o + os.path.getsize(f))
subprocess.run(['objcopy'] + a + [stub, 'axis.efi'], check=True)
PY
ls -l vmlinuz initrd.xz axis.efi
mkdir -p /mnt/c/axislab && cp axis.efi /mnt/c/axislab/axis.efi && ls -l /mnt/c/axislab/
