// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E029. Authenticated recovery envelope. Lab only, incompatible with v3.
#include "timed.h"

enum { STAMP=8, TAG=16, EXTRA=STAMP+TAG, PAYLOAD=AXIS_OVERHEAD+4 };
enum policy { BASE, MAC_ONLY, CLOCK, GUARDED };
static const uint64_t ms=S/1000;
typedef struct {
    int policy, skew, guard, accepted;
    uint64_t boot, high;
} gate;
static gate g;

static void mac(uint8_t tag[32], const axis_peer *pair, const uint8_t *src,
                const uint8_t *dst, const uint8_t *msg, size_t n) {
    static const char label[]="AXIS E029 recovery request";
    uint8_t ids[64], key[32];
    memcpy(ids,src,32);
    memcpy(ids+32,dst,32);
    axis_hmac(key,pair->psk,32,label,sizeof label-1,ids,sizeof ids);
    axis_hmac(tag,key,32,msg,n,NULL,0);
    axis_wipe(key,sizeof key);
}
// Attach to each outbound business packet, without knowing the restart time.
static int wrap(pkt *p, uint64_t stamp) {
    if (p->len<AXIS_OVERHEAD || p->len>1232-EXTRA) return 0;
    for (int i=0;i<STAMP;i++) p->m[p->len++]=(uint8_t)(stamp>>(8*i));
    uint8_t tag[32];
    mac(tag,&peer_of(0,1)->hs,N[0].d.id.pub,N[1].d.id.pub,p->m,p->len);
    memcpy(p->m+p->len,tag,TAG);
    axis_wipe(tag,sizeof tag);
    p->len+=TAG;
    return 1;
}
static int allow(const pkt *p,gate *s,uint64_t now) {
    if (p->len<AXIS_OVERHEAD+EXTRA || p->len>1232 ||
        axis_msg_type(p->m,p->len)!=AXIS_MSG_DATA) return 0;
    size_t n=p->len-TAG;
    uint64_t stamp=0;
    for (int i=0;i<STAMP;i++) stamp|=(uint64_t)p->m[n-STAMP+i]<<(8*i);
    if (s->policy!=MAC_ONLY && (stamp<s->boot+s->guard*ms ||
        stamp>now+s->guard*ms || stamp<=s->high)) return 0;
    uint8_t tag[32];
    axis_peer *pair=&peer_of(1,0)->hs; // one provisioned peer in this fixture
    mac(tag,pair,pair->pub,N[1].d.id.pub,p->m,n);
    int good=!axis_ct_compare(p->m+n,tag,TAG);
    axis_wipe(tag,sizeof tag);
    if (!good) return 0;
    s->high=stamp;
    s->accepted++;
    return 1;
}
static int unwrap(pkt *p,int known) {
    if (g.policy==BASE) return 1;
    // Only A's business payload uses the experimental envelope. Fixed
    // fixture length identifies it. A real format needs a discriminator.
    if (!p->to || p->len!=PAYLOAD+EXTRA) return known;
    if (!known && !allow(p,&g,T)) return 0;
    p->len-=EXTRA;
    return 1;
}
static void controls(void) {
    reset(2);
    know(0,1,1);
    know(1,0,0);
    send_data(0,1);
    settle();
    CHECK(send_data(0,1));
    pkt raw=Q[qh++%256], old=raw;
    CHECK(wrap(&old,T));
    axis_slot *slot=peer_of(1,0)->cur;
    CHECK(slot && !held(slot));
    slot_wipe(&N[1].d,slot);
    static const axis_keypair zero_kp;
    static const axis_aead zero_ctl;
    CHECK(!slot->in_use && !memcmp(&slot->kp,&zero_kp,sizeof zero_kp));
    CHECK(!memcmp(&slot->ctl,&zero_ctl,sizeof zero_ctl));
    restart_node(1,0);
    gate s={.policy=MAC_ONLY,.boot=T+ms};
    CHECK(allow(&old,&s,T+ms) && allow(&old,&s,T+ms));
    s=(gate){.policy=CLOCK,.boot=T+ms};
    CHECK(!allow(&old,&s,T+ms));
    pkt fresh=raw;
    CHECK(wrap(&fresh,T+ms));
    uint8_t wrong[32];
    memcpy(wrong,peer_of(1,0)->hs.psk,32);
    peer_of(1,0)->hs.psk[0]^=1;
    CHECK(!allow(&fresh,&s,T+2*ms));
    memcpy(peer_of(1,0)->hs.psk,wrong,32);
    axis_wipe(wrong,sizeof wrong);
    CHECK(!allow(&raw,&s,T+2*ms));
    for (size_t i=0;i<fresh.len*8;i++) {
        pkt bad=fresh;
        bad.m[i/8]^=1u<<(i%8);
        CHECK(!allow(&bad,&s,T+2*ms));
    }
    CHECK(!s.high && !s.accepted);
    CHECK(allow(&fresh,&s,T+2*ms) && !allow(&fresh,&s,T+3*ms));
    // Routing metadata is unavailable to A behind NAT. A copied valid
    // request arriving first via another source still passes the gate.
    gate race={.policy=CLOCK,.boot=T+ms};
    pkt copy=fresh;
    copy.from=ep_of(3);
    CHECK(allow(&copy,&race,T+2*ms) && !allow(&fresh,&race,T+3*ms));
    gate rollback={.policy=CLOCK,.boot=T-ms};
    CHECK(allow(&old,&rollback,T+ms));
    gate fast={.policy=CLOCK,.boot=T+ms};
    pkt ahead=raw;
    CHECK(wrap(&ahead,T+5*ms));
    CHECK(allow(&ahead,&fast,T+6*ms));
    gate safe={.policy=GUARDED,.guard=5,.boot=T+ms};
    CHECK(!allow(&ahead,&safe,T+6*ms));
    // Treat the same authenticated field as a logical serial. Model
    // restored durable state, without an actual storage implementation.
    gate durable={.policy=CLOCK,.high=T};
    CHECK(!allow(&old,&durable,T+ms));
    gate lagged={.policy=CLOCK,.high=T-1};
    CHECK(allow(&old,&lagged,T+ms));
    CHECK(allow(&fresh,&durable,T+2*ms)); // previously unseen serial
    puts("slot-wipe=zero durable-duplicate=drop lagged-write=accept unseen-serial=accept");
    raw.len=1232-EXTRA;
    CHECK(wrap(&raw,T) && raw.len==1232);
    raw.len=1233-EXTRA;
    CHECK(!wrap(&raw,T));
    printf("tamper=%zu wrong-key=drop bare=drop duplicate=drop MAC-only-repeat=accept redirected-first=accept rollback=accept ahead=accept guarded-old=drop\n",fresh.len*8);
}
enum flow { ONE, BOTH, COLD, BURST };
static int trial(int flow,int policy,int r,int phase,int skew,int guard) {
    reset(2);
    head=tail=drop=dropped=unknown=resets=lose_ack=mute=0;
    delay=r/2;
    g=(gate){.policy=policy,.skew=skew,.guard=guard};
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
    int at=flow==COLD?0:2000+phase,first=-1,back=-1;
    for (int t=0;t<at+2200;t++,T+=ms) {
        if (t==at) {
            CHECK(!g.accepted && !resets);
            N[0].ep=ep_of(2);
            restart_node(1,0);
            N[1].got_data=0;
            g.boot=T;
        }
        receive(t);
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
                if (send_data(0,1) && policy) {
                    pkt *p=&Q[(qt-1)%256];
                    CHECK(p->len==PAYLOAD && p->to==1 && wrap(p,T+(int64_t)g.skew*(int64_t)ms));
                }
            }
            if ((flow==BOTH && t<at && N[1].got_data) || first>=0) send_data(1,0);
        }
        flush(t);
        if (back>=0 && t>at+back+3*r+400) break;
    }
    CHECK(first>=r*2 && back>first && N[1].got_data>2 && N[0].got_data>2);
    CHECK(resets && (!policy || g.accepted==resets));
    return first;
}
#ifdef E029_COST
#define main recovery_suite_main
#endif
int main(void) {
    controls();
    unwrap_request=unwrap;
    const char *labels[]={"one","both","cold","burst"};
    puts("rtt flow n | D008, MAC-only, clock, guarded(+5,0,-5 ms). Range and paired wins incl ties");
    for (int r=10;r<=100;r*=10) for (int f=ONE;f<=BURST;f++) {
        int n=f==COLD?1:f==BURST?370:1000;
        int lo[6]={5000,5000,5000,5000,5000,5000},hi[6]={0},met[6]={0};
        for (int i=0;i<n;i++) {
            int base=0;
            for (int j=0;j<6;j++) {
                int v=trial(f,j<3?j:GUARDED,r,i,j<3?0:(4-j)*5,j<3?0:5);
                if (!j) base=v;
                if (v<=base) met[j]++;
                if (v<lo[j]) lo[j]=v;
                if (v>hi[j]) hi[j]=v;
            }
        }
        printf("%d %s %d",r,labels[f],n);
        for (int j=0;j<6;j++) printf(" | %d..%d %d",lo[j],hi[j],met[j]);
        puts("");
    }
    reset(0);
    return fails!=0;
}
