// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E046. Self-generated device events only. No sockets or transcript output.
#include "src/device.c"
#define main existing_device_tests
#include "tests/test_device.c"
#undef main
#include <assert.h>

enum { TRIALS=128, CLIENTS=2, EPOCHS=4 };
typedef struct { uint64_t last; int valid, samples, next; } stream;
static void observe(stream *s,const uint8_t *p) {
    uint64_t v=0;
    for (int i=7;i>=0;i--) v=(v<<8)|p[i];
    if (s->valid) {
        s->samples++;
        s->next+=v==s->last+1;
    }
    s->last=v;
    s->valid=1;
}
typedef struct { uint8_t first[AXIS_HS1_LEN], diff[AXIS_HS1_LEN]; int count, empty; } stats;
static void hello(stats *h,const pkt *m) {
    assert(m->len==AXIS_HS1_LEN && m->m[0]==AXIS_MSG_HELLO);
    if (!h->count) memcpy(h->first,m->m,m->len);
    for (size_t j=0;j<m->len;j++) h->diff[j]|=h->first[j]^m->m[j];
    h->empty+=!memcmp(m->m+AXIS_HS1_MAC1+16,(uint8_t[16]){0},16);
    h->count++;
}
static int fixed(const stats *h) {
    int count=0;
    for (size_t j=0;j<sizeof h->diff;j++) count+=!h->diff[j];
    return count;
}
int main(void) {
    const int scoped=AXIS_PROTOCOL_VERSION==247;
    stream receipt={0},cookie={0};
    stats cold={0},warm={0},retry={0};
    int delivered=0, rotations=0, echoed=0;
    for (int test=0;test<TRIALS;test++) {
        reset(3);
        receipt.valid=cookie.valid=0;
        for (int i=1;i<=CLIENTS;i++) {
            uint8_t pair[32];
            assert(!axis_randombytes(pair,sizeof pair));
            assert(axis_device_add_peer(&N[i].d,N[0].d.id.pub,pair,&N[0].ep));
            assert(axis_device_add_peer(&N[0].d,N[i].d.id.pub,pair,NULL));
            axis_wipe(pair,sizeof pair);
        }
        N[0].under_load=1;
        for (int epoch=0;epoch<EPOCHS;epoch++) {
            T+=(epoch==2?125:1)*S;
            uint64_t before=N[0].d.biscuits.key_ns;
            for (int i=1;i<=CLIENTS;i++) {
                qh=qt=0;
                axis_dpeer *a=peer_of(i,0), *b=peer_of(0,i);
                axis_out out={0};
                int cached=a->cookie_ns && T-a->cookie_ns<AXIS_COOKIE_SECRET_LIFE_NS;
                assert(cached==(!scoped && epoch%2));
                initiate(&N[i].d,a,T,&out);
                emit(i,&out);
                deliver();
                int h=cached?0:2;
                assert(qh==qt && qt==h+4);
                hello(epoch%2?&warm:&cold,Q);
                if (h) {
                    assert(Q[1].len==AXIS_COOKIE_LEN && Q[1].m[0]==AXIS_MSG_COOKIE);
                    observe(&cookie,Q[1].m+8);
                    hello(&retry,Q+2);
                    assert(!memcmp(Q[0].m,Q[2].m,AXIS_HS1_MAC1));
                }
                const pkt *r=Q+h+1,*c=Q+h+2;
                assert(r->len==AXIS_HS2_LEN && c->len==AXIS_HS3_LEN);
                assert(!memcmp(r->m+1100,c->m+12,AXIS_BISCUIT_LEN));
                assert(!memcmp(Q[h].m+4,r->m+8,4) && !memcmp(r->m+4,c->m+8,4));
                echoed++;
                observe(&receipt,r->m+1100);
                assert(a->cur && b->cur && N[0].d.biscuits.next_no==(uint64_t)(2*epoch+i));
                if (scoped) assert(!a->cookie_ns && !memcmp(a->cookie,(uint8_t[16]){0},16));
#if AXIS_PROTOCOL_VERSION != 3
                assert(b->cur->accepted_no+1==N[0].d.biscuits.next_no);
#endif
                uint64_t n=b->handshakes;
                axis_out answer;
                int rc;
                axis_device_control(&N[0].d,T,1,c->m,c->len,&N[i].ep,&answer,&rc);
                assert(rc==AXIS_HS_EREPLAY && b->handshakes==n);
                uint64_t x=N[0].got_from[i],y=N[i].got_from[0];
                assert(send_data(i,0) && send_data(0,i));
                deliver();
                assert(N[0].got_from[i]==x+1 && N[i].got_from[0]==y+1);
                delivered+=2;
            }
            if (epoch==2) {
                assert(N[0].d.biscuits.key_ns>before);
                rotations++;
            }
        }
    }
    printf("version=%d hello=%d cookie=%d cold=%d warm=%d retry=%d fixed=%d/%d/%d empty=%d/%d/%d\n",
       AXIS_PROTOCOL_VERSION,AXIS_HS1_LEN,AXIS_COOKIE_LEN,cold.count,warm.count,retry.count,
       fixed(&cold),fixed(&warm),fixed(&retry),cold.empty,warm.empty,retry.empty);
    printf("receipt_adjacent=%d/%d cookie_adjacent=%d/%d rotations=%d echoes=%d replay_checks=%d delivered=%d\n",
       receipt.next,receipt.samples,cookie.next,cookie.samples,rotations,echoed,echoed,delivered);
    int priv=AXIS_PROTOCOL_VERSION==246 || scoped;
    assert(receipt.next==(priv?0:receipt.samples) && cookie.next==(priv?0:cookie.samples));
    assert(cold.empty==(priv?0:cold.count) && !warm.empty && !retry.empty);
    assert(fixed(&cold)==(priv?4:20) && fixed(&warm)==4 && fixed(&retry)==4);
    reset(0);
    return fails!=0;
}
