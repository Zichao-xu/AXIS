// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E030. One implicit grant per session versus one per packet. Lab only.
#include "timed.h"
enum { BODY=AXIS_OVERHEAD+4, TAG=16 };
enum policy { D008, SINGLE, PIN, SERIAL, SYNC, BLOCK };
enum flow { ONE, BOTH, COLD, BURST };
static const uint64_t ms=S/1000;
static const uint64_t grant=UINT64_C(1)<<32; // issued at fixture setup
static uint64_t state, durable, due;
static int mode, writes;
static pkt pending;
static axis_endpoint trusted;

// Single pair and direction. Grant generation is provisioned to A only
// for this session. The low word is a spent bit or the next sequence.
static void tag(uint8_t out[32],const pkt *p,int tx,uint32_t gen) {
    static const char label[]="AXIS E030 ticket";
    uint8_t key[32],ctx[68];
    axis_peer *peer=&peer_of(tx?0:1,tx?1:0)->hs;
    memcpy(ctx,tx?N[0].d.id.pub:peer->pub,32);
    memcpy(ctx+32,tx?peer->pub:N[1].d.id.pub,32);
    for (int i=0;i<4;i++) ctx[64+i]=(uint8_t)(gen>>(8*i));
    axis_hmac(key,peer->psk,32,label,sizeof label-1,ctx,sizeof ctx);
    axis_hmac(out,key,32,p->m,BODY,NULL,0);
    axis_wipe(key,sizeof key);
}
static void attach(pkt *p) {
    uint8_t h[32];
    CHECK(p->len==BODY);
    tag(h,p,1,grant>>32);
    memcpy(p->m+BODY,h,TAG);
    p->len+=TAG;
    axis_wipe(h,sizeof h);
}
// Evaluate before any mutation. Zero means no receipt may be committed.
static uint64_t propose(const pkt *p,uint64_t current,int policy,int known) {
    uint32_t idx;
    if (!(current>>32) || p->len!=BODY+TAG || axis_peek_index(p->m,p->len,&idx)) return 0;
    if (!known && policy==PIN && !eq(&p->from,&trusted)) return 0;
    uint8_t h[32];
    tag(h,p,0,current>>32);
    int ok=!axis_ct_compare(h,p->m+BODY,TAG);
    axis_wipe(h,sizeof h);
    if (!ok) return 0;
    if (known && policy<SERIAL) return current;
    uint32_t seq=le32(p->m+8);
    if (policy<SERIAL) return (uint32_t)current?0:current+1;
    if (le32(p->m+12) || seq==UINT32_MAX || seq<(uint32_t)current) return 0;
    return (current & ~UINT64_C(0xffffffff)) | ((uint64_t)seq+1);
}
// Reserve 16 counters on the first use. Skip the unspent tail on reboot.
static uint64_t reserve(uint64_t next) {
    uint64_t limit=(next & ~UINT64_C(0xffffffff)) | UINT32_MAX;
    return next+15>limit?limit:next+15;
}
static int unwrap(pkt *p,int known) {
    if (mode==D008) return 1;
    if (!p->to || p->len!=BODY+TAG) return known;
    uint64_t next=propose(p,state,mode,known);
    if (!next) return 0;
    if (next>durable) {
        writes++;
        durable=mode==BLOCK?reserve(next):next;
    }
    state=next;
    p->len-=TAG;
    if (!known && mode==SYNC) {
        CHECK(!due);
        pending=*p;
        due=T+ms;
        return 0;
    }
    return 1;
}
static int trial(int flow,int r,int phase,int policy) {
    reset(2);
    head=tail=drop=dropped=unknown=resets=lose_ack=mute=writes=0;
    delay=r/2;
    mode=policy;
    due=0;
    durable=state=grant;
    trusted=N[0].ep;
    axis_dpeer *a=know(0,1,1);
    know(1,0,0);
    send_data(0,1);
    flush(0);
    for (int i=1;i<=4;i++) {
        T+=delay*ms;
        receive(i*delay);
    }
    settle();
    CHECK(a->cur && a->cur->have_token);
    uint32_t oldidx=a->cur->kp.local_index;
    T+=AXIS_KEEPALIVE_NS+S;
    int at=flow==COLD?0:2000+phase,first=-1,back=-1;
    for (int t=0;t<at+1500;t++,T+=ms) {
        if (t==at) {
            CHECK(!resets);
            N[0].ep=ep_of(2);
            restart_node(1,0);
            state=durable;
            N[1].got_data=0;
        }
        receive(t);
        if (due && T>=due) {
            axis_out o;
            lost_index(&N[1].d,le32(pending.m+4),&pending.from,T,&o);
            emit(1,&o);
            due=0;
        }
        if (t>=at && N[1].got_data && first<0) { first=t-at; N[0].got_data=0; }
        if (first>=0 && N[0].got_data && back<0) back=t-at;
        if (!(t%100)) {
            cap_q=1;
            tick(0,&spare);
            tick(1,&spare);
            cap_q=0;
        }
        if (!(t%10)) {
            if (flow!=BURST || t%370<130) {
                if (send_data(0,1) && policy && a->cur && a->cur->kp.local_index==oldidx)
                    attach(&Q[(qt-1)%256]);
            }
            if ((flow==BOTH && t<at && N[1].got_data) || first>=0) send_data(1,0);
        }
        flush(t);
        if (back>=0 && t>at+back+3*r+400) break;
    }
    if (first>=0) CHECK(first>=2*r && back>first && N[1].got_data>2 && N[0].got_data>2);
    if (policy==D008 || policy>=SERIAL) CHECK(first>=0);
    if (policy==SINGLE) CHECK(resets==1 && writes==1);
    if (policy==PIN) CHECK(first<0 && writes<=1);
    return first;
}
#ifndef TICKET_TEST
int main(void) {
    unwrap_request=unwrap;
    const char *name[]={"one","both","cold","burst"};
    puts("RTT flow phases | D008 single pinned serial serial+1ms block16. ms range, met, no delivery by 1500ms, max commits");
    for (int r=10;r<=100;r*=10) for (int f=ONE;f<=BURST;f++) {
        int n=f==COLD?1:f==BURST?370:1000;
        int lo[6]={1500,1500,1500,1500,1500,1500},hi[6]={0},met[6]={0},miss[6]={0},peak[6]={0};
        for (int i=0;i<n;i++) {
            int base=0;
            for (int j=D008;j<=BLOCK;j++) {
                int v=trial(f,r,i,j);
                if (!j) base=v;
                if (writes>peak[j]) peak[j]=writes;
                if (v<0) { miss[j]++; continue; }
                if (v<=base) met[j]++;
                if (v<lo[j]) lo[j]=v;
                if (v>hi[j]) hi[j]=v;
            }
        }
        printf("%d %s %d",r,name[f],n);
        for (int j=0;j<=BLOCK;j++) printf(" | %d..%d %d %d %d",miss[j]==n?-1:lo[j],miss[j]==n?-1:hi[j],met[j],miss[j],peak[j]);
        puts("");
    }
    reset(0);
    return fails!=0;
}
#endif
