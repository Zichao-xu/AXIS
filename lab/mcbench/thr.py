# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
import os, time, collections
def snap():
    d = {}
    for pid in os.listdir('/proc'):
        if not pid.isdigit(): continue
        try: comm = open(f'/proc/{pid}/comm').read().strip()
        except: continue
        if comm not in ('axis-mt', 'iperf3'): continue
        cl = open(f'/proc/{pid}/cmdline').read().replace('\0', ' ')
        role = ('I' if '-r i' in cl else 'R') if comm == 'axis-mt' else ('cli' if ' -c ' in cl else 'srv')
        for t in os.listdir(f'/proc/{pid}/task'):
            try:
                st = open(f'/proc/{pid}/task/{t}/stat').read()
                name = st[st.index('(')+1:st.rindex(')')]; f = st[st.rindex(')')+2:].split()
                d[(role, name, t)] = int(f[11]) + int(f[12])
            except: pass
    return d
def si():
    f = open('/proc/stat').readline().split(); return int(f[7]), sum(int(x) for x in f[1:9])
a = snap(); s0 = si(); time.sleep(2); b = snap(); s1 = si()
agg = collections.defaultdict(float)
for k in b:
    if k in a: agg[(k[0], k[1])] += (b[k] - a[k]) / 2.0  # ticks/s at 100 Hz = percent
print('   softirq %.1f thr |' % ((s1[0]-s0[0])/(s1[1]-s0[1])*32), ' ' + '  '.join(f'{r}:{n}={v:.0f}%' for (r, n), v in sorted(agg.items()) if v >= 5))
