// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E029. CPU cost of one envelope, excluding the existing data AEAD.
#include <time.h>
#define E029_COST
#include "recovery.c"
#undef main

int main(void) {
    reset(2);
    know(0,1,1);
    know(1,0,0);
    const int count=20000;
    for (int run=1;run<=3;run++) for (int size=4;size<=1176;size+=1172) {
        pkt p={.m={AXIS_MSG_DATA,AXIS_PROTOCOL_VERSION}};
        clock_t start=clock();
        for (int i=1;i<=count;i++) {
            p.len=AXIS_OVERHEAD+size;
            CHECK(wrap(&p,T+i));
        }
        clock_t mid=clock();
        for (int i=0;i<count;i++) {
            gate s={.policy=CLOCK,.boot=T};
            CHECK(allow(&p,&s,T+count));
        }
        clock_t end=clock();
        double scale=1e6/CLOCKS_PER_SEC/count;
        printf("run=%d payload=%d n=%d wrap_us=%.3f verify_us=%.3f\n",
               run,size,count,(mid-start)*scale,(end-mid)*scale);
    }
    reset(0);
    return fails!=0;
}
