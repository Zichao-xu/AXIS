# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
cd /opt/axis
S() { sync; }
echo "== env"; uname -r; nproc; grep -m1 'model name' /proc/cpuinfo; free -m | sed -n 2p
grep . /sys/devices/system/cpu/vulnerabilities/spec_rstack_overflow /sys/devices/system/cpu/cpufreq/policy0/scaling_governor 2>/dev/null; lsmod | grep -E "^(veth|sp5100)" ; S
ip netns add axa; ip netns add axb
ip link add va numtxqueues 16 numrxqueues 16 type veth peer vb numtxqueues 16 numrxqueues 16
ip link set va netns axa; ip link set vb netns axb
ip -n axa addr add 10.88.0.1/24 dev va; ip -n axb addr add 10.88.0.2/24 dev vb
for n in axa axb; do ip -n $n link set lo up; done; ip -n axa link set va up; ip -n axb link set vb up
ip netns exec axa ethtool -K va gro on >/dev/null; ip netns exec axb ethtool -K vb gro on >/dev/null
head -c 64 /dev/urandom | od -An -tx1 | tr -d ' \n' > /tmp/k; echo >> /tmp/k; chmod 600 /tmp/k
perf3() { ip netns exec axa iperf3 -c $1 -t 5 -P $2 -f g 2>/dev/null | awk '/sender/{r=$(NF-1)} /receiver/{g=$(NF-2)} END{printf "%s Gb/s retr %s\n", g, r}'; }
# per-thread CPU % of axis-mt / iperf3 over 2 s, plus softirq in threads (busybox only)
snap() { for p in /proc/[0-9]*; do c=$(cat $p/comm 2>/dev/null) || continue
    case $c in axis-mt) case "$(tr '\0' ' ' < $p/cmdline)" in *"-r i"*) r=I;; *) r=R;; esac;; iperf3) r=ip;; *) continue;; esac
    for t in $p/task/*; do awk -v r=$r '{s=$0; sub(/^[^(]*\(/,"",s); n=s; sub(/\).*/,"",n); sub(/^[^)]*\) /,"",s); split(s,f," "); print r":"n, f[12]+f[13]}' $t/stat 2>/dev/null; done; done; }
thr() { snap > /tmp/s0; a=$(head -1 /proc/stat); sleep 2; snap > /tmp/s1; b=$(head -1 /proc/stat)
  echo "$a" "$b" | awk -v n=$(nproc) '{si=$19-$8; t=0; for(i=13;i<=20;i++) t+=$i; for(i=2;i<=9;i++) t-=$i; printf "   softirq %.1f thr |", si/t*n}'
  awk 'NR==FNR{a[$1]+=$2; next} {b[$1]+=$2} END{for(k in b){v=(b[k]-a[k])/2; if(v>=5) printf " %s=%.0f%%", k, v}; print ""}' /tmp/s0 /tmp/s1; }
echo "== R0 baseline veth, no tunnel"
ip netns exec axb iperf3 -s -D -B 10.88.0.2 >/dev/null 2>&1; sleep 0.3
for f in 1 8 16; do echo "  flows=$f $(perf3 10.88.0.2 $f)"; done; pkill -f "iperf3 -s"; sleep 0.3; S
echo "== R1 udpbench (recv args | send args)"
ur() { ip netns exec axb ./udpbench recv -l 9000 -t 5 $1 & sleep 0.5; ip netns exec axa ./udpbench send -d 10.88.0.2 -l 9000 -t 5 $2; wait; }
for a in "-P 1 -R 1|-P 1 -S 1" "-P 1 -R 1|-P 1 -S 2" "-P 1 -R 1|-P 1 -S 4" "-P 1 -R 1|-P 1 -S 6" "-P 1 -R 1|-P 1 -S 12" "-P 1 -R 4|-P 1 -S 4" "-P 4 -R 1|-P 4 -S 8" "-P 4 -R 1|-P 4 -S 12" "-P 8 -R 1|-P 8 -S 16"; do
  echo "  [${a%%|*} | ${a#*|}]"; ur "${a%%|*}" "${a#*|}"; S; done
echo "== R2 handoff"
for a in "-K 1 -C 0" "-K 1 -C 2" "-K 4 -C 8" "-K 1 -C 8" "-K 4 -C 16" "-K 1 -C 4 -w 1500"; do ./handoff $a 2>&1 | tail -1; done; S
one() { # $1 build $2 knobs $3 label [$4 perf]
  B=/opt/axis/$1/axis-mt
  ip netns exec axb $B -k /tmp/k -r r -l 51999 -a 10.79.0.2 -P 10.79.0.1 $2 2>/tmp/b.log &
  sleep 0.5
  ip netns exec axa $B -k /tmp/k -r i -p 10.88.0.2:51999 -a 10.79.0.1 -P 10.79.0.2 $2 2>/tmp/a.log &
  sleep 0.5; ip netns exec axa ping -c 2 -i 0.2 -W 1 10.79.0.2 >/dev/null || echo "  ping FAILED"
  ip netns exec axb iperf3 -s -D -B 10.79.0.2 >/dev/null 2>&1; sleep 0.3
  echo "== R3 $3 [$1] ($2)"
  for f in 1 8; do
    (sleep 2; thr > /tmp/thr.txt) & sp=$!
    echo "  flows=$f $(perf3 10.79.0.2 $f)"; wait $sp; sleep 0.2; cat /tmp/thr.txt
    S
  done
  pkill -f "iperf3 -s"; pkill -f axis-mt; sleep 0.5
  grep -h "rejected" /tmp/b.log | sed 's/.*| rx/  B rx/' | cut -c1-120
}
one build   "-n 1 -q 1 -c 0 -w 0" "lane L=1"
one build   "-n 4 -q 4 -c 0 -w 0" "lane L=4"
one build64 "-n 4 -q 4 -c 0 -w 0" "lane L=4, window 65536"
one build64 "-n 8 -q 8 -c 0 -w 0" "lane L=8, window 65536"
one buildrj2 "-n 4 -q 4 -c 0 -w 0" "lane L=4, window 65536, 2 batches in flight"
one build64 "-n 1 -q 4 -c 4 -w 4" "single port Q4C4W4"
one build64 "-n 1 -q 8 -c 8 -w 8" "single port Q8C8W8"
one build64 "-n 4 -q 8 -c 8 -w 8" "combo P4Q8C8W8, window 65536"
ip netns del axa; ip netns del axb
