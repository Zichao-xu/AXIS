// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E044. Reuse E028's device simulation, demand schedule and loss controls.
#define AXIS_GRID_EMBEDDED
#include "feedback.c"
#include <assert.h>

int main(void) {
    observe_empty=empty_rx;
    for (int r=10;r<=100;r*=10) {
        for (int s=ONE;s<=BURST_RESTART;s++) {
            if (s!=ONE && s!=BOTH && s!=COLD && s!=DOWN && s!=BURST_RESTART) continue;
            int n=s==ONE || s==BOTH?1000:s==BURST_RESTART?370:1;
            for (int i=0;i<n;i++) {
                printf("%d %s %d",r,names[s],i);
                for (int j=0;j<5;j++) {
                    force_cookie=j>=3;
                    extra_check=j==2 || j==4;
                    int t=trial(s,j?VERIFY:BASE,r,i);
                    assert(t>=0 && N[1].d.stat_cookies_sent==(uint64_t)force_cookie);
                    printf(" %d",t);
                }
                puts("");
            }
        }
        force_cookie=0;
        for (int j=0;j<=1;j++) {
            extra_check=j;
            int controls=0,starts=0;
            for (int s=ONE;s<=BURST_RESTART;s++) {
                if (s==ONE || s==BOTH || s==COLD || s==DOWN || s==BURST_RESTART) continue;
                assert(trial(s,VERIFY,r,0)<0);
                starts+=a.starts;
                controls++;
                if (s==IDLE || s==LONG || s==LEGACY)
                    printf("# %d checks=%d %s probes=%d receipts=%d\n",r,2+j,names[s],a.checks,b.count);
            }
            printf("# %d checks=%d controls=%d false_starts=%d\n",r,2+j,controls,starts);
            if (j) {
                extra_loss=1;
                assert(trial(TRIPLE,VERIFY,r,0)<0);
                printf("# %d checks=3 receipt_and_three_replies_lost starts=%d\n",r,a.starts);
                extra_loss=0;
            }
        }
    }
    reset(0);
    return fails!=0;
}
