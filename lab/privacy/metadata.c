// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E042. Device simulator only. Count relationships, never emit packets or values.
#define main device_test_main
#include "tests/test_device.c"
#undef main
#include <assert.h>

enum { TRIALS=128, EPOCHS=3, CLIENTS=2 };

static void pair_with(int i) {
    uint8_t p[32];
    assert(!axis_randombytes(p,sizeof p));
    assert(axis_device_add_peer(&N[i].d,N[0].d.id.pub,p,&N[0].ep));
    assert(axis_device_add_peer(&N[0].d,N[i].d.id.pub,p,NULL));
    axis_wipe(p,sizeof p);
}

static void study(int pressure) {
    int flights=0, retries=0, adjacent=0, rotations=0, delivered=0;
    for (int test=0;test<TRIALS;test++) {
        reset(CLIENTS+1);
        N[0].under_load=pressure;
        for (int i=1;i<=CLIENTS;i++) pair_with(i);
        uint64_t prior=0;
        for (int epoch=0;epoch<EPOCHS;epoch++) {
            if (epoch) T+=125*S; // rekey case from test_device
            uint64_t before=N[0].d.biscuits.key_ns;
            for (int i=1;i<=CLIENTS;i++) {
                qh=qt=0;
                axis_out out;
                axis_keypair *old=axis_device_tx(&N[i].d,peer_of(i,0),T,&out);
                if (old) axis_keypair_put(old);
                assert(out.len==AXIS_HS1_LEN);
                emit(i,&out);
                deliver();
                assert(qh==qt && qt>=4 && qt<256);
                int h=0;
                if (pressure) {
                    assert(Q[1].m[0]==AXIS_MSG_COOKIE);
                    h=2;
                    retries++;
                }
                assert(qt==h+4);
                pkt *hello=Q+h,*resp=Q+h+1,*conf=Q+h+2,*ack=Q+h+3;
                assert(hello->len==AXIS_HS1_LEN && resp->len==AXIS_HS2_LEN);
                assert(conf->len==AXIS_HS3_LEN && ack->len==AXIS_OVERHEAD);
                assert(!memcmp(hello->m+4,resp->m+8,4));
                assert(!memcmp(hello->m+4,conf->m+4,4));
                assert(!memcmp(resp->m+4,conf->m+8,4));
                assert(!memcmp(hello->m+4,ack->m+4,4));
                assert(!memcmp(resp->m+1100,conf->m+12,AXIS_BISCUIT_LEN));
                uint64_t no=0;
                for (int b=7;b>=0;b--) no=(no<<8)|resp->m[1100+b];
                if (epoch || i>1) {
                    assert(no==prior+1);
                    adjacent++;
                }
                prior=no;
                flights++;
                uint64_t a=N[0].got_from[i],b=N[i].got_from[0];
                assert(send_data(i,0) && send_data(0,i));
                deliver();
                assert(N[0].got_from[i]==a+1 && N[i].got_from[0]==b+1);
                delivered+=2;
            }
            if (epoch) {
                assert(N[0].d.biscuits.key_ns>before);
                rotations++;
            }
        }
    }
    printf("version=%d pressure=%d trials=%d handshakes=%d cookie_retries=%d index_and_receipt_echoes=%d adjacent_numbers=%d rotations=%d data_delivered=%d\n",
           AXIS_PROTOCOL_VERSION,pressure,TRIALS,flights,retries,flights,adjacent,rotations,delivered);
}
int main(void) {
    study(0);
    study(1);
    reset(0);
    return fails!=0;
}
