#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E043. Count bytes in prior measurements and check the size-only bounds.
set -eu
cd "$(dirname "$0")/../.."
awk '
function absval(x) {return x<0?-x:x}
function profile(label,h,r,c,k,   n,full,empty,common) {
    for(n=0;n<=limit;n++) {
        full+=(n>=h)
        empty+=(n>=h-16)
        common+=(n>=h && n>=h-16)
    }
    if (full!=limit-h+1 || common!=full || full<1 || empty!=full+16) exit 1
    printf "%s hello=%d spare=%d full_lengths=%d empty_if_omitted=%d common=%d normal=%d pressure=%d loss=%d\n",label,h,limit-h,full,empty,common,h+r+c+32,2*h+k+r+c+32,h+r+2*c+32
}
BEGIN {
    limit=1232
    # Historical ledgers from E033 and E034. Exclude E038 from optional omission.
    profile("E033-scan",1224,1188,132,64)
    profile("E033-index",1232,1196,140,72)
    profile("E034-C",1232,1188,140,64)
}
/scenario=/ {
    v=$1
    if(v!="version=3" && v!="version=239") exit 1
    if(++seen[v,$2]!=1 || $3!="runs=256" || $4!="shape_matches=256") exit 1
    sub(/^lengths=/,"",$7)
    if($(NF-1)!=36 || $NF!=-36 || $(NF-2)!=-32) exit 1
    sum=0
    for(i=7;i<=NF-2;i++) {
        if(absval($i+0)>limit) exit 1
        sum+=absval($i+0)
    }
    total[v,$2]=sum
    if($2=="scenario=normal.pcap") {h[v]=$7+0;r[v]=-$8;c[v]=$9+0}
    if($2=="scenario=pressure.pcap") k[v]=-$8
    rows++
}
END {
    if(rows!=6) exit 1
    for(j=0;j<=1;j++) {
        v=j?"version=239":"version=3"
        if(h[v]!=1184+4+4+16+16+8*j || r[v]!=1188+8*j || c[v]!=132+8*j || k[v]!=48+16*j) exit 1
        normal=h[v]+r[v]+c[v]+32
        if(total[v,"scenario=normal.pcap"]!=normal || total[v,"scenario=pressure.pcap"]!=normal+h[v]+k[v] || total[v,"scenario=loss.pcap"]!=normal+c[v]) exit 1
        profile(v,h[v],r[v],c[v],k[v])
    }
}' "${1:-docs/kb/experiments/data/E041-fields.txt}"
