// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E037. Offline only, built against a disposable core by biscuit.sh.
#define KERNEL_LAB
#include "scale.c"
#ifndef GUEST37
#include <netinet/in.h>
#include "kmode_core.h"
_Static_assert(AXIS_PROTOCOL_VERSION==237 && AXIS_BISCUIT_LEN==64,"lab copy required");
static axis_endpoint source37;
static axis_device client37;

static pkt packet37(const axis_out *o) {
    pkt m={.len=o->len};
    memcpy(m.m,o->msg,m.len);
    return m;
}
static void native37(pkt *m,const axis_identity *r) {
    int off=position(m->m[0]);
    mac16(m->m+off,r->mac1_key,32,m->m,off);
}
#endif
static unsigned visits,finishes;
// Open once before any response. The public-ID MAC is only a local adapter.
// Count every peer touched, including in the slow reference comparison.
static int verify37(axis_device *d,const pkt *wire,pkt *native,axis_session_keys *keys,
                    uint64_t *number,int reference) {
    visits=finishes=0;
    int gate=-1;
    if (reference) {
        gate=select_peer(wire,d->npeers,FILTER);
        if (gate<0) return -1;
    }
    *native=*wire;
    if (reference) native->len-=8;
    if (axis_msg_type(native->m,native->len)!=AXIS_MSG_CONF) return -1;
    mac16(native->m+AXIS_HS3_MAC1,d->id.mac1_key,32,native->m,AXIS_HS3_MAC1);
    axis_hs3 r;
    if (axis_hs3_open(&d->id,&d->biscuits,native->m,native->len,&r)) return -1;
    int found=-1;
    *number=r.biscuit_no;
    if (r.slot>=d->npeers) goto done;
    policy=SCAN;
    if (reference) {
        // C on the outer gate and a full scan for inner authentication.
        for (size_t j=0;j<d->npeers;j++) {
            visits++;
            axis_dpeer *p=d->peers+j;
            if (p->removed) continue;
            finishes++;
            if (!axis_hs3_finish(&p->hs,&r,keys) && j==r.slot && gate==(int)j &&
                r.biscuit_no>=p->first_biscuit) found=(int)j;
        }
    } else {
        visits++;
        axis_dpeer *p=d->peers+r.slot;
        if (p->removed || r.biscuit_no<p->first_biscuit ||
            !admit(wire,peers+r.slot,1)) goto done;
        finishes++;
        if (!axis_hs3_finish(&p->hs,&r,keys)) found=(int)r.slot;
    }
done:
    axis_wipe(&r,sizeof r);
    return found;
}
static int receive37(axis_device *d,uint64_t now,const axis_endpoint *from,const pkt *wire,int load,axis_out *out) {
    axis_session_keys keys={0};
    pkt native;
    uint64_t no;
    out->len=0;
    int result=AXIS_HS_EAUTH;
    int i=verify37(d,wire,&native,&keys,&no,0);
    if (i<0) goto done;
    axis_dpeer *p=d->peers+i;
    axis_index_entry *e=ix_find(d,keys.local_index);
    if (!axis_replay_check(&d->biscuit_seen,no)) {
        axis_slot *s=e && e->kind==IX_SLOT?e->ptr:NULL;
        if (s && s->peer==p && !s->we_initiated && s->accepted_no==no &&
            s->kp.remote_index==keys.remote_index && alive(s,now))
            confirm(s,from,out);
        result=AXIS_HS_EREPLAY;
        goto done;
    }
    if (e) goto done;
    if (!cookie_gate(d,now,load,native.m,AXIS_HS3_MAC1,from,out)) {
        result=AXIS_HS_ECOOKIE;
        goto done;
    }
    axis_slot *s=install(d,p,&keys,now,0);
    if (!s) goto done;
    axis_replay_commit(&d->biscuit_seen,no);
    s->accepted_no=no;
    p->prev=p->cur;
    p->cur=s;
    p->token_due=1;
    set_ep(p,from);
    confirm(s,from,out);
    result=0;
done:
    axis_wipe(&keys,sizeof keys);
    return result;
}
#ifndef GUEST37
static entry tx37,rx37,back37;
static pkt begin37(int i,int n) {
    axis_endpoint server=ep_of(1);
    CHECK(!axis_device_init(&client37,seeds[i],1));
    axis_dpeer *a=axis_device_add_peer(&client37,hub.id.pub,psk[i],&server);
    derive(&tx37,a->hs.psk,client37.id.pub,hub.id.pub,1);
    derive(&rx37,a->hs.psk,hub.id.pub,client37.id.pub,1);
    axis_out o;
    CHECK(!axis_device_tx(&client37,a,T,&o));
    pkt h=packet37(&o);
    expanded sender;
    expand(&sender,&tx37);
    envelope(&h,&tx37,&sender,FILTER);
    axis_wipe(&sender,sizeof sender);
    int slot=select_peer(&h,n,FILTER);
    CHECK(slot==i);
    if (slot<0) abort();
    axis_dpeer *p=hub.peers+slot;
    derive(&back37,p->hs.psk,hub.id.pub,p->hs.pub,1);
    h.len-=8;
    native37(&h,&hub.id);
    axis_biscuits_rotate(&hub.biscuits,T);
    pkt r={.len=AXIS_HS2_LEN};
    CHECK(!axis_hs2_create(&hub.id,&hub.biscuits,slot,ix_new(&hub),h.m,h.len,r.m));
    policy=SCAN;
    protect(&r,&back37);
    CHECK(admit(&r,&rx37,1));
    native37(&r,&hub.id);
    int rc;
    axis_device_control(&client37,T,0,r.m,r.len,&server,&o,&rc);
    CHECK(!rc && o.len==AXIS_HS3_LEN && a->next && !a->cur);
    pkt c=packet37(&o);
    protect(&c,&tx37);
    return c;
}
static void end37(void) {
    axis_device_free(&client37);
    axis_wipe(&tx37,sizeof tx37);
    axis_wipe(&rx37,sizeof rx37);
    axis_wipe(&back37,sizeof back37);
}
static void reject37(const pkt *m) {
    axis_out o;
    uint64_t cookies=hub.stat_cookies_sent;
    CHECK(receive37(&hub,T,&source37,m,1,&o)==AXIS_HS_EAUTH && !o.len && visits<=1 && finishes<=1);
    CHECK(cookies==hub.stat_cookies_sent);
}
static pkt cookie37(const pkt *c) {
    axis_out o,y;
    CHECK(receive37(&hub,T,&source37,c,1,&y)==AXIS_HS_ECOOKIE && y.len==AXIS_COOKIE_LEN);
    pkt k=packet37(&y);
    policy=SCAN;
    protect(&k,&back37);
    CHECK(admit(&k,&rx37,1));
    axis_endpoint server=ep_of(1);
    int rc;
    axis_device_control(&client37,T,0,k.m,AXIS_COOKIE_LEN,&server,&o,&rc);
    CHECK(!rc && o.len==AXIS_HS3_LEN);
    pkt retry=packet37(&o);
    protect(&retry,&tx37);
    return retry;
}

static unsigned changes;
static int target;
static int command37(km *k,int op,const void *body,int len,void *r,int rlen) {
    uint32_t peer;
    memcpy(&peer,body,sizeof peer);
    CHECK(peer==(unsigned)target);
    if (op==AXIS_KIF_ADD_KEY) changes|=1;
    if (op==AXIS_KIF_SET_TX) changes|=2;
    return 0;
}
static void data37(axis_slot *s,axis_slot *r,int i) {
    uint8_t bytes[96]={0},status;
    axis_buf b={bytes,4,sizeof bytes};
    memcpy(bytes+AXIS_HDR_LEN,&i,4);
    CHECK(axis_seal_batch(&s->kp,&b,1)==1);
    CHECK(axis_open_batch(&r->kp,&b,1,&status)==1 && b.len==4 &&
          !memcmp(bytes+AXIS_HDR_LEN,&i,4));
}
static void run37(int i,int n,km *mock) {
    pkt c=begin37(i,n);
    axis_dpeer *p=hub.peers+i,*a=client37.peers;
    axis_out y;
    if (i==0) {
        for (size_t b=0;b<c.len*8;b++) {
            pkt damaged=c;
            damaged.m[b/8]^=1u<<(b%8);
            reject37(&damaged);
        }
        pkt inner=c;
        inner.m[AXIS_HS3_MAC1-1]^=1;
        protect(&inner,&tx37);
        reject37(&inner);
        CHECK(finishes==1);
        CHECK(!p->cur);
    }
    if (n>1) {
        pkt swapped=c;
        protect(&swapped,&peers[(i+1)%n]);
        reject37(&swapped);
        CHECK(!finishes);
    }
    int load=i%2==0;
    if (load) c=cookie37(&c);
    CHECK(!receive37(&hub,T,&source37,&c,load,&y) && y.len==AXIS_OVERHEAD && y.peer==p);
    CHECK(visits==1 && finishes==1 && p->handshakes==1);
    if (mock) {
        changes=0;
        target=(int)(y.peer-hub.peers);
        km_sync(mock,target,T);
        CHECK(changes==3 && mock->tx[i]==p->cur->kp.local_index);
    }
    // Lose first confirmation. A duplicate must confirm without reinstalling.
    CHECK(receive37(&hub,T,&source37,&c,load,&y)==AXIS_HS_EREPLAY && y.len==AXIS_OVERHEAD);
    CHECK(visits==1 && finishes==1 && p->handshakes==1);
    pkt bad=c;
    bad.m[AXIS_HS3_MAC1]^=1;
    reject37(&bad);
    axis_buf confirmation={y.msg,(uint32_t)y.len,sizeof y.msg};
    uint8_t status;
    CHECK(axis_open_batch(&a->next->kp,&confirmation,1,&status)==1);
    axis_endpoint server=ep_of(1);
    axis_device_rx_ok(&client37,a,&a->next->kp,&server,T,0);
    CHECK(a->cur && p->cur);
    data37(a->cur,p->cur,i);
    data37(p->cur,a->cur,i);
    end37();
}
static void lifecycle37(void) {
    provision(2);
    pkt early=begin37(0,2);
    end37();
    pkt later=begin37(1,2);
    axis_out answer;
    CHECK(!receive37(&hub,T,&source37,&later,0,&answer) && answer.peer==hub.peers+1);
    CHECK(!receive37(&hub,T,&source37,&early,0,&answer) && answer.peer==hub.peers);
    end37();
    pkt c=begin37(0,2);
    CHECK(!axis_device_remove_peer(&hub,0));
    reject37(&c);
    CHECK(axis_device_add_peer(&hub,client37.id.pub,psk[0],NULL)==hub.peers);
    reject37(&c);
    CHECK(!finishes);
    end37();
    c=begin37(0,2);
    T+=AXIS_BISCUIT_KEY_LIFE_NS;
    axis_biscuits_rotate(&hub.biscuits,T);
    axis_out o;
    CHECK(!receive37(&hub,T,&source37,&c,0,&o) && o.len==AXIS_OVERHEAD);
    T+=AXIS_BISCUIT_KEY_LIFE_NS;
    axis_biscuits_rotate(&hub.biscuits,T);
    reject37(&c);
    end37();
    c=begin37(1,2);
    axis_device_free(&hub);
    provision(2);
    axis_biscuits_rotate(&hub.biscuits,T);
    reject37(&c);
    end37();
    pkt old=begin37(1,2);
    uint8_t replacement[32];
    CHECK(!axis_randombytes(replacement,32));
    CHECK(!axis_device_remove_peer(&hub,1));
    CHECK(axis_device_add_peer(&hub,client37.id.pub,replacement,NULL)==hub.peers+1);
    reject37(&old);
    CHECK(!finishes);
    axis_wipe(replacement,sizeof replacement);
    end37();
    hub.biscuits.next_no=UINT64_MAX;
    uint8_t m1[AXIS_HS1_LEN],m2[AXIS_HS2_LEN];
    CHECK(!axis_device_init(&client37,seeds[0],1));
    axis_dpeer *a=axis_device_add_peer(&client37,hub.id.pub,psk[0],NULL);
    CHECK(!axis_hs1_create(&a->hs,1,m1));
    CHECK(axis_hs2_create(&hub.id,&hub.biscuits,0,1,m1,sizeof m1,m2)==AXIS_HS_ESTATE);
    CHECK(hub.biscuits.next_no==UINT64_MAX);
    end37();
    axis_device_free(&hub);
}
static double cost37(pkt *c,int n,int slow) {
    pkt tmp=*c;
    if (slow) {
        uint64_t hint=aes_hint(aes+n-1,tmp.m+AXIS_HS3_MAC1);
        memcpy(tmp.m+tmp.len,&hint,8);
        tmp.len+=8;
        c=&tmp;
    }
    int count=slow?16384/n:4096;
    uint64_t start=now35();
    for (int i=0;i<count;i++) {
        axis_session_keys k;
        pkt native;
        uint64_t no;
        CHECK(verify37(&hub,c,&native,&k,&no,slow)==n-1);
        CHECK(finishes==(unsigned)(slow?n:1));
        axis_wipe(&k,sizeof k);
    }
    return (now35()-start)/1000./count;
}
int main(void) {
    T=S;
    axis_kif_ep ep={.family=4,.addr={192,0,2,1}};
    km_ep_from(&source37,&ep);
    CHECK(!axis_randombytes(hubseed,32));
    for (int i=0;i<MAX;i++) {
        CHECK(!axis_randombytes(seeds[i],32));
        CHECK(!axis_randombytes(psk[i],32));
    }
    int sizes[]={1,16,64,512,1024};
    for (int j=0;j<5;j++) {
        int n=sizes[j];
        provision(n);
        km mock={.dev=&hub,.npeers=n,.cmd=command37};
        hub.export_keys=n==16;
        pkt c=begin37(n-1,n);
        double slow=cost37(&c,n,1),fast=cost37(&c,n,0);
        end37();
        for (int i=0;i<n;i++) run37(i,n,n==16?&mock:NULL);
        printf("n=%d C_scan_us=%.3f sealed_us=%.3f pairs=%d cookies=%d duplicate=%d flips=%d sync_mock=%d failures=%d\n",
               n,slow,fast,n,(n+1)/2,n,AXIS_HS3_LEN*8,n==16?n:0,fails);
        axis_device_free(&hub);
        if (fails) return 1;
    }
    lifecycle37();
    axis_wipe(psk,sizeof psk);
    axis_wipe(seeds,sizeof seeds);
    axis_wipe(hubseed,sizeof hubseed);
    axis_wipe(peers,sizeof peers);
    axis_wipe(sorted,sizeof sorted);
    axis_wipe(aes,sizeof aes);
    printf("reorder remove readd_same rekey rotation expiry restart exhaustion failures=%d\n",fails);
    return fails!=0;
}

#endif
