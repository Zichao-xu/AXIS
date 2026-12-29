# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
BEGIN { split("D008 two three two_cookie three_cookie",name) }
/^#/ { print; next }
{
    key=$1 " " $2
    if (NF!=8 || $3!=n[key]++) exit 1
    if (n[key]==1) order[++groups]=key
    for(i=1;i<=5;i++) {
        t=$(i+3)+0
        if(t<=0) exit 1
        if(n[key]==1 || t<lo[key,i]) lo[key,i]=t
        if(t>hi[key,i]) hi[key,i]=t
        if(t<=$4+$1) met[key,i]++
        if(t<=$4+2*$1) two[key,i]++
        if(t<=$4+1000) sec[key,i]++
        if(i>3 && t>$(i+1)+$1) stretch[key,i]++
    }
    rows++
}
END {
    if(rows!=4744 || groups!=10) exit 1
    print "rtt_ms case n policy min_ms max_ms D008+1rtt D008+2rtt D008+1s cookie_cost_over_1rtt"
    for(j=1;j<=groups;j++) for(i=1;i<=5;i++) {
        key=order[j]
        print key,n[key],name[i],lo[key,i],hi[key,i],met[key,i]+0,two[key,i]+0,sec[key,i]+0,stretch[key,i]+0
    }
}
