// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E031. Lab filter on A's HELLO and CONF. Incompatible with native v3.
#include "timed.h"
static const uint64_t ms=S/1000;
enum { BASE, NOW, HALF, RTT, LATE, STALE, BLIND };
enum { ONE, BOTH, COLD, BURST };
static axis_endpoint hint;
static int copies,accepted;
static int offset(const pkt *p) {
    int t=axis_msg_type(p->m,p->len);
    return p->to!=1 ? 0 : t==AXIS_MSG_HELLO ? AXIS_HS1_MAC1 : t==AXIS_MSG_CONF ? AXIS_HS3_MAC1 : 0;
}
// Derive from the ordered IDs and the source as seen by the receiver.
// A can only use an independent local observation of the external tuple.
static void proof(uint8_t out[16],const pkt *p,const axis_endpoint *addr,int tx) {
    uint8_t ctx[70], key[32], h[32];
    static const char label[]="AXIS E031 path";
    axis_peer *pair=&peer_of(tx?0:1,tx?1:0)->hs;
    memcpy(ctx,tx?N[0].d.id.pub:pair->pub,32);
    memcpy(ctx+32,tx?pair->pub:N[1].d.id.pub,32);
    CHECK(addr->len==6);
    memcpy(ctx+64,addr->b,6);
    axis_hmac(key,pair->psk,32,label,sizeof label-1,ctx,sizeof ctx);
    int pos=offset(p);
    axis_hmac(h,key,32,p->m,pos,p->m+pos+16,16);
    memcpy(out,h,16);
    axis_wipe(key,sizeof key);
    axis_wipe(h,sizeof h);
}
static void seal_control(pkt *p) {
    int pos=offset(p);
    if (pos) proof(p->m+pos,p,&hint,1);
}
static int verify(pkt *p) {
    int pos=offset(p);
    if (!pos) return 0;
    uint8_t h[16];
    proof(h,p,&p->from,0);
    if (axis_ct_compare(h,p->m+pos,16)) return 0;
    mac16(p->m+pos,N[1].d.id.mac1_key,32,p->m,pos);
    return 1;
}
static int race(pkt *p) {
    if (!offset(p)) return 1;
    pkt copy=*p;
    copy.from.b[5]^=1; // same host, different external port, arrives first
    CHECK(!verify(&copy));
    copies++;
    if (!verify(p)) return 0;
    accepted++;
    return 1;
}
static int run(int f,int r,int phase,int policy,int load) {
    reset(2);
    head=tail=drop=dropped=unknown=resets=lose_ack=copies=accepted=0;
    mute=policy!=BASE;
    delay=r/2;
    wrap_control=NULL;
    unwrap_control=NULL;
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
    T+=AXIS_KEEPALIVE_NS+S;
    int at=f==COLD?0:2000+phase,first=-1,back=-1;
    int lag=policy==HALF?r/2:policy==RTT?r:policy==LATE?r+1:0;
    hint=N[0].ep;
    for (int t=0;t<at+1500;t++,T+=ms) {
        if (t==at) {
            N[0].ep=ep_of(2);
            restart_node(1,0);
            N[1].got_data=0;
            N[1].under_load=load;
            if (policy) {
                wrap_control=seal_control;
                unwrap_control=race;
            }
        }
        receive(t);
        if (t==at+lag && policy && policy!=BLIND) {
            if (policy!=STALE) hint=ep_of(2); // explicit oracle input
            axis_out o={0};
            initiate(&N[0].d,a,T,&o);
            CHECK(o.len==AXIS_HS1_LEN);
            emit(0,&o);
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
            if (f!=BURST || t%370<130) send_data(0,1);
            if ((f==BOTH && t<at && N[1].got_data) || first>=0) send_data(1,0);
        }
        flush(t);
        if (back>=0 && t>at+back+3*r+400) break;
    }
    if (policy) CHECK(!resets);
    if (policy==STALE || policy==BLIND) {
        CHECK(first<0 && !accepted && copies==(policy==STALE));
    } else {
        CHECK(first>=2*r && back>first && N[1].got_data>2 && N[0].got_data>2);
        CHECK(eq(&peer_of(1,0)->ep,&N[0].ep));
        if (policy) CHECK(accepted==copies && accepted>=2);
    }
    return first;
}
#ifndef PATH_CONTROLS
int main(void) {
    const char *name[]={"one","both","cold","burst"};
    puts("RTT flow n | D008 lag0 halfRTT RTT RTT+1ms. ms range, paired successes");
    for (int r=10;r<=100;r*=10) {
        for (int f=ONE;f<=BURST;f++) {
            int n=f==COLD?1:f==BURST?370:1000;
            int lo[5]={1500,1500,1500,1500,1500},hi[5]={0},met[5]={0};
            for (int i=0;i<n;i++) {
                int base=0;
                for (int j=BASE;j<=LATE;j++) {
                    int v=run(f,r,i,j,0);
                    if (!j) base=v;
                    if (v>=0 && v<=base) met[j]++;
                    if (v<lo[j]) lo[j]=v;
                    if (v>hi[j]) hi[j]=v;
                }
            }
            printf("%d %s %d",r,name[f],n);
            for (int j=0;j<=LATE;j++) printf(" | %d..%d %d",lo[j],hi[j],met[j]);
            puts("");
        }
        for (int f=ONE;f<=BURST;f++) {
            int blind=run(f,r,0,BLIND,0),stale=run(f,r,0,STALE,0);
            int base=run(f,r,0,BASE,1),event=run(f,r,0,NOW,1);
            printf("control %d %s phase0 blind=%d stale=%d loaded-D008=%d loaded-event=%d\n",r,name[f],blind,stale,base,event);
        }
    }
    reset(0);
    return fails!=0;
}
#endif
