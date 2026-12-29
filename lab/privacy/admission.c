// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E033. Offline first-flight pair admission, never linked into AXIS.
#include <time.h>
#include "timed.h"

enum { V3=-1, SCAN, INDEX };
enum { BOTH_LOST=7, DENY_RETRY=8, FRESH_RETRY=9 };
static int deny_retry,duplicate;
typedef struct { uint8_t key[32], id[8]; } entry;
static int policy,discard;
static pkt saved[6];
static entry routes[2]; // indexed by receiving endpoint in the one-pair runs

static void derive(entry *e,const uint8_t *psk,const uint8_t *src,const uint8_t *dst,uint32_t generation) {
    static const char label[]="AXIS E033 admission";
    uint8_t info[68],h[32];
    memcpy(info,src,32);
    memcpy(info+32,dst,32);
    for (int i=0;i<4;i++) info[64+i]=(uint8_t)(generation>>(8*i));
    axis_hmac(e->key,psk,32,label,sizeof label-1,info,sizeof info);
    axis_hmac(h,e->key,32,"lookup",6,NULL,0);
    memcpy(e->id,h,8);
    axis_wipe(h,sizeof h);
}
static int cmp(const void *a,const void *b) {
    return memcmp(((const entry *)a)->id,((const entry *)b)->id,8);
}
static int position(int t) {
    switch (t) {
        case AXIS_MSG_HELLO: return AXIS_HS1_MAC1;
        case AXIS_MSG_RESP: return AXIS_HS2_MAC1;
        case AXIS_MSG_CONF: return AXIS_HS3_MAC1;
        case AXIS_MSG_COOKIE: return AXIS_COOKIE_LEN;
        default: return 0;
    }
}
static void tag(uint8_t out[16],const pkt *p,const entry *e,int off) {
    uint8_t h[32];
    axis_hmac(h,e->key,32,p->m,off,p->m+off+16,p->len-off-16);
    memcpy(out,h,16);
    axis_wipe(h,sizeof h);
}
static void protect(pkt *p,const entry *e) {
    int off=position(axis_msg_type(p->m,p->len));
    CHECK(off);
    if (off==AXIS_COOKIE_LEN) p->len+=16;
    if (policy==INDEX) {
        memcpy(p->m+p->len,e->id,8);
        p->len+=8;
    }
    CHECK(p->len<=1232);
    tag(p->m+off,p,e,off);
}
// Sorted at provisioning time. A collision must never select an arbitrary peer.
static int admit(const pkt *p,const entry *table,size_t count) {
    if (!count || p->len<4 || p->len>1232) return 0;
    int off=position(p->m[0]);
    if (!off) return 0;
    size_t native=off==AXIS_COOKIE_LEN?AXIS_COOKIE_LEN:off+32;
    if (p->len!=native+(off==AXIS_COOKIE_LEN?16:0)+(policy==INDEX?8:0) ||
        axis_msg_type(p->m,native)!=p->m[0]) return 0;
    if (policy==INDEX) {
        entry lookup={0};
        memcpy(lookup.id,p->m+p->len-8,8);
        const entry *e=bsearch(&lookup,table,count,sizeof(*table),cmp);
        if (!e || (e>table && !cmp(e-1,e)) || (e+1<table+count && !cmp(e,e+1))) return 0;
        table=e;
        count=1;
    }
    int matches=0;
    for (size_t i=0;i<count;i++) {
        uint8_t h[16];
        tag(h,p,&table[i],off);
        matches+=axis_ct_compare(h,p->m+off,16)==0;
    }
    return matches==1;
}
static int unwrap(pkt *p) {
    if (discard && p->m[0]==discard) { discard=0; dropped++; return 0; }
    if (policy==V3) return 1;
    if (!admit(p,&routes[p->to],1)) return 0;
    if (p->m[0]==AXIS_MSG_CONF && peer_of(1,0)->cur &&
        p->len==saved[5].len && !memcmp(p->m,saved[5].m,p->len)) {
        duplicate++;
        if (deny_retry) return 0;
    }
    int off=position(p->m[0]);
    if (policy==INDEX) p->len-=8;
    if (off==AXIS_COOKIE_LEN) p->len-=16;
    else mac16(p->m+off,N[1].d.id.mac1_key,32,p->m,off);
    return 1;
}
static void wrap(pkt *p) {
    if (policy==V3) return;
    int type=axis_msg_type(p->m,p->len);
    if (!position(type)) return;
    int src=1-p->to;
    entry tx;
    derive(&tx,peer_of(src,p->to)->hs.psk,N[src].d.id.pub,N[p->to].d.id.pub,1);
    protect(p,&tx);
    axis_wipe(&tx,sizeof tx);
    if (!saved[type].len) saved[type]=*p;
}
static size_t replay(pkt p,int load) {
    if (!unwrap(&p)) return 0;
    axis_out o;
    int rc;
    axis_device_control(&N[p.to].d,T,load,p.m,p.len,&p.from,&o,&rc);
    if (position(axis_msg_type(o.msg,o.len))) {
        pkt response={.len=o.len,.to=1-p.to};
        memcpy(response.m,o.msg,o.len);
        wrap(&response);
        return response.len;
    }
    return o.len;
}
static void checks(void) {
    size_t flips=0;
    for (int t=1;t<=5;t++) if (position(t)) {
        pkt p=saved[t];
        const entry *e=&routes[p.to];
        CHECK(p.len && admit(&p,e,1) && !admit(&p,NULL,0));
        CHECK(!admit(&p,&routes[1-p.to],1));
        entry wrong=*e;
        wrong.key[0]^=1;
        CHECK(!admit(&p,&wrong,1));
        entry dup[2]={*e,*e};
        CHECK(!admit(&p,dup,2));
        entry future;
        derive(&future,peer_of(p.to,1-p.to)->hs.psk,N[1-p.to].d.id.pub,N[p.to].d.id.pub,2);
        CHECK(!admit(&p,&future,1));
        for (size_t i=0;i<p.len*8;i++) {
            pkt q=p;
            q.m[i/8]^=1u<<(i%8);
            CHECK(!admit(&q,e,1));
            flips++;
        }
        axis_wipe(&future,sizeof future);
        axis_wipe(&wrong,sizeof wrong);
        axis_wipe(dup,sizeof dup);
    }
    printf("mode=%d bit_changes_rejected=%zu sizes=%zu/%zu/%zu cookie=%zu\n",
           policy,flips,saved[1].len,saved[2].len,saved[5].len,saved[3].len);
}
static void trial(int load,int loss,int mismatch) {
    reset(2);
    head=tail=unknown=resets=dropped=lose_ack=0;
    delay=5;
    deny_retry=loss==DENY_RETRY || loss==FRESH_RETRY;
    duplicate=0;
    drop=(loss==AXIS_MSG_DATA || loss>=BOTH_LOST)?AXIS_MSG_DATA:0;
    discard=drop?0:loss;
    wrap_control=wrap;
    unwrap_control=unwrap;
    memset(saved,0,sizeof saved);
    axis_dpeer *a=know(0,1,1),*b=know(1,0,0);
    if (mismatch) a->hs.psk[0]^=1;
    for (int i=0;i<2;i++) derive(&routes[i],peer_of(i,1-i)->hs.psk,N[1-i].d.id.pub,N[i].d.id.pub,1);
    N[1].under_load=load;
    uint64_t start=T;
    send_data(0,1);
    flush(0);
    int first=-1;
    for (int t=1;t<=5200;t++) {
        T=start+t*S/1000;
        receive(t);
        if (mismatch && t==delay) {
            CHECK(!b->cur && !N[1].d.biscuits.next_no && !N[1].d.stat_cookies_sent && head==tail);
            printf("mode=%d load=%d wrong_pair=silent\n",policy,load);
            axis_wipe(routes,sizeof routes);
            return;
        }
        if (loss>=BOTH_LOST && t==100) drop=AXIS_MSG_DATA;
        if (!(t%100)) {
            if (loss==FRESH_RETRY && a->conf_pending && T-a->last_sent_ns>=AXIS_REKEY_TIMEOUT_NS) {
                axis_out fresh={0};
                initiate(&N[0].d,a,T,&fresh);
                CHECK(fresh.len==AXIS_HS1_LEN);
                emit(0,&fresh);
            }
            cap_q=1;
            tick(0,&spare);
            tick(1,&spare);
            cap_q=0;
        }
        if (a->cur && b->cur && first<0) {
            first=t;
            CHECK(send_data(0,1) && send_data(1,0));
        }
        flush(t);
        if (N[0].got_data && N[1].got_data) break;
    }
    if (loss==DENY_RETRY) {
        CHECK(first<0 && dropped==2 && duplicate==1 && b->handshakes==1);
        printf("mode=%d load=%d deny_identical_CONF=no_confirmation_by_5200ms\n",policy,load);
        axis_wipe(routes,sizeof routes);
        return;
    }
    if (policy!=V3 && loss==BOTH_LOST) CHECK(duplicate==1);
    CHECK(first>0 && N[0].got_data && N[1].got_data && !resets && dropped==(loss>=BOTH_LOST?2:!!loss));
    uint64_t installs=loss==FRESH_RETRY?2:1;
    CHECK(a->handshakes==installs && b->handshakes==installs);
    if (!loss && policy!=V3) {
        if (load) checks();
        uint64_t n=b->handshakes;
        size_t hello=replay(saved[1],load);
        size_t conf=replay(saved[5],load);
        CHECK(hello==(load?saved[3].len:saved[2].len));
        CHECK(conf==AXIS_OVERHEAD && n==b->handshakes);
        printf("mode=%d load=%d replay_HELLO=%zu replay_CONF=%zu new_sessions=0\n",policy,load,hello,conf);
    }
    printf("mode=%d load=%d drop_type=%d confirmed_ms=%d bidirectional=ok\n",policy,load,loss,first);
    axis_wipe(routes,sizeof routes);
}
static void bench(void) {
    entry table[1024];
    uint8_t pair[32]={1};
    for (int i=0;i<1024;i++) derive(table+i,pair,N[0].d.id.pub,N[1].d.id.pub,i+100);
    table[0]=routes[1];
    pkt p=saved[1],bad=p;
    bad.m[AXIS_HS1_MAC1]^=1; // known selector, no valid tag
    for (int n=1;n<=1024;n=n==512?1024:n*8) {
        qsort(table,n,sizeof(entry),cmp);
        CHECK(admit(&p,table,n) && !admit(&bad,table,n));
        int loops=policy==INDEX?10000:8192/n;
        clock_t t=clock();
        for (int i=0;i<loops;i++) CHECK(!admit(&bad,table,n));
        printf("mode=%d entries=%d bad_tag_us=%.3f\n",policy,n,1e6*(clock()-t)/CLOCKS_PER_SEC/loops);
    }
    axis_wipe(table,sizeof table);
}
#ifdef ADMISSION_LIBRARY
#define main admission_suite_main
#endif
int main(void) {
    (void)restart_node;
    const int losses[]={0,AXIS_MSG_HELLO,AXIS_MSG_RESP,AXIS_MSG_CONF,AXIS_MSG_DATA,BOTH_LOST,AXIS_MSG_COOKIE};
    for (policy=V3;policy<=INDEX;policy++) {
        for (int load=0;load<=1;load++) {
            if (policy!=V3) {
                trial(load,0,1);
                trial(load,DENY_RETRY,0);
                trial(load,FRESH_RETRY,0);
            }
            for (int i=0;i<6+load;i++) trial(load,losses[i],0);
        }
        if (policy==V3) continue;
        derive(&routes[1],peer_of(1,0)->hs.psk,N[0].d.id.pub,N[1].d.id.pub,1);
        bench();
        axis_wipe(routes,sizeof routes);
    }
    reset(0);
    return fails!=0;
}
