// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E035. Real v3 peers, one hub, local process. Never transmit benchmark traffic.
#define LOOKUP_LIBRARY
#include "private-lookup.c"
#undef main
#include <inttypes.h>
static uint8_t seeds[MAX][32],hubseed[32],psk[MAX][32];
static axis_device hub;
static pkt samples[MAX];
static unsigned map_index[MAX];
static uint64_t times_ns[MAX];
static uint64_t now35(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (uint64_t)ts.tv_sec*S+ts.tv_nsec;
}
static void provision(int n) {
    CHECK(!axis_device_init(&hub,hubseed,n));
    uint8_t pub[32];
    for (int i=0;i<n;i++) {
        axis_node_id(pub,seeds[i]);
        CHECK(axis_device_add_peer(&hub,pub,psk[i],NULL)==&hub.peers[i]);
        derive(peers+i,hub.peers[i].hs.psk,pub,hub.id.pub,1);
        expand(aes+i,peers+i);
        sorted[i]=peers[i];
    }
    qsort(sorted,n,sizeof(entry),cmp);
    for (int i=0;i<n;i++) {
        entry *e=bsearch(peers+i,sorted,n,sizeof(entry),cmp);
        if (!e) abort();
        map_index[e-sorted]=i;
    }
}
static int select_peer(const pkt *p,int n,int kind) {
    if (kind==FILTER) {
        int slot;
        variant=FILTER;
        return resolve(p,n,&slot);
    }
    int off=position(p->m[0]);
    if (!off || p->len!=(size_t)off+32+(kind==INDEX?8:0)) return -1;
    if (kind==INDEX) {
        entry lookup={0};
        memcpy(lookup.id,p->m+p->len-8,8);
        entry *e=bsearch(&lookup,sorted,n,sizeof(entry),cmp);
        if (!e || (e>sorted && !cmp(e,e-1)) || (e+1<sorted+n && !cmp(e,e+1))) return -1;
        uint8_t h[16];
        tag(h,p,e,off);
        return axis_ct_compare(h,p->m+off,16)?-1:(int)map_index[e-sorted];
    }
    int found=-1,count=0;
    for (int i=0;i<n;i++) {
        uint8_t h[16];
        tag(h,p,peers+i,off);
        if (!axis_ct_compare(h,p->m+off,16)) { found=i; count++; }
    }
    return count==1?found:-1;
}
static void envelope(pkt *p,const entry *e,const expanded *k,int kind) {
    if (kind==FILTER) { variant=FILTER; encode(p,e,k,0); }
    else { policy=kind; protect(p,e); }
}
static int bind_conf(axis_device *dev,const pkt *p,int ix) {
    axis_hs3 r;
    axis_session_keys keys;
    if (axis_hs3_open(&dev->id,&dev->biscuits,p->m,p->len,&r)) return 0;
    int ok=!axis_hs3_finish(&dev->peers[ix].hs,&r,&keys);
    axis_wipe(&r,sizeof r);
    axis_wipe(&keys,sizeof keys);
    return ok;
}
static int open_gate(axis_device *dev,pkt *p,int n,int kind) {
    int ix=select_peer(p,n,kind);
    if (ix<0) return -1;
    if (kind!=SCAN) p->len-=8;
    int off=position(p->m[0]);
    mac16(p->m+off,dev->id.mac1_key,32,p->m,off);
    if (p->m[0]==AXIS_MSG_CONF && !bind_conf(dev,p,ix)) return -1;
    return ix;
}
#ifndef KERNEL_LAB
static void data(axis_slot *s,axis_slot *r,int ix) {
    uint8_t bytes[96]={0},status;
    axis_buf b={bytes,4,sizeof bytes};
    memcpy(bytes+AXIS_HDR_LEN,&ix,4);
    CHECK(axis_seal_batch(&s->kp,&b,1)==1);
    CHECK(axis_open_batch(&r->kp,&b,1,&status)==1 && b.len==4 &&
          !memcmp(bytes+AXIS_HDR_LEN,&ix,4));
}
static void pair_run(int i,int n,int kind) {
    axis_device client;
    CHECK(!axis_device_init(&client,seeds[i],1));
    axis_endpoint server=ep_of(1),src=ep_of(0);
    src.b[4]=i>>8;
    src.b[5]=i;
    axis_dpeer *a=axis_device_add_peer(&client,hub.id.pub,psk[i],&server);
    axis_dpeer *b=hub.peers+i;
    entry tx,reply,reverse;
    expanded sender;
    derive(&tx,a->hs.psk,client.id.pub,hub.id.pub,1);
    derive(&reply,b->hs.psk,hub.id.pub,b->hs.pub,1);
    derive(&reverse,a->hs.psk,hub.id.pub,client.id.pub,1);
    expand(&sender,&tx);
    int rc;
    axis_out o,y;
    CHECK(!axis_device_tx(&client,a,T,&o));
    for (int f=0;f<2;f++) {
        pkt p={.len=o.len};
        memcpy(p.m,o.msg,o.len);
        if (!f) samples[i]=p;
        if (f && n>1) {
            pkt swapped=p;
            int j=(i+1)%n;
            envelope(&swapped,peers+j,aes+j,kind);
            CHECK(select_peer(&swapped,n,kind)==j);
            CHECK(open_gate(&hub,&swapped,n,kind)==-1 && !b->cur);
        }
        envelope(&p,&tx,&sender,kind);
        CHECK(open_gate(&hub,&p,n,kind)==i);
        axis_dpeer *selected=axis_device_control(&hub,T,0,p.m,p.len,&src,&y,&rc);
        CHECK(rc==AXIS_HS_OK);
        if (!f) {
            CHECK(!selected && y.len==AXIS_HS2_LEN);
            pkt resp={.len=y.len};
            memcpy(resp.m,y.msg,y.len);
            policy=SCAN;
            protect(&resp,&reply);
            CHECK(admit(&resp,&reverse,1));
            mac16(resp.m+AXIS_HS2_MAC1,hub.id.mac1_key,32,resp.m,AXIS_HS2_MAC1);
            axis_device_control(&client,T,0,resp.m,resp.len,&server,&o,&rc);
            CHECK(!rc && o.len==AXIS_HS3_LEN && !a->cur);
        } else CHECK(selected==b && b->cur && y.len==AXIS_OVERHEAD);
    }
    axis_buf confirmation={y.msg,(uint32_t)y.len,sizeof y.msg};
    uint8_t status;
    CHECK(axis_open_batch(&a->next->kp,&confirmation,1,&status)==1);
    axis_device_rx_ok(&client,a,&a->next->kp,&server,T,0);
    CHECK(a->cur && b->handshakes==1);
    data(a->cur,b->cur,i);
    data(b->cur,a->cur,i);
    axis_device_free(&client);
    axis_wipe(&tx,sizeof tx);
    axis_wipe(&reply,sizeof reply);
    axis_wipe(&reverse,sizeof reverse);
    axis_wipe(&sender,sizeof sender);
}
static void stress(int n,int kind,int seconds) {
    for (int i=0;i<n;i++) envelope(samples+i,peers+i,aes+i,kind);
    uint64_t hist[2001]={0},valid=0,bad=0,total=0,peak=0;
    uint64_t start=now35(),end=start;
    do {
        int i=((total+total/10)*617)%n;
        pkt *p=samples+i;
        int invalid=total%10!=0;
        p->m[32]^=invalid;
        uint64_t t=now35();
        int which=select_peer(p,n,kind);
        end=now35();
        p->m[32]^=invalid;
        if (which!=(invalid?-1:i)) abort();
        if (invalid) bad++;
        else {
            uint64_t ns=end-t;
            if (ns>peak) peak=ns;
            hist[ns/100<2000?ns/100:2000]++;
            valid++;
        }
        total++;
    } while (end-start<(uint64_t)seconds*S);
    uint64_t sum=0;
    int p99=0;
    for (;p99<2000;p99++) { sum+=hist[p99]; if (sum*100>=valid*99) break; }
    printf("%c n=%d seconds=%.2f good=%llu bad=%llu rate=%.0f valid_p99_bucket_us=%.1f max_us=%.1f\n",
           'A'+kind,n,(end-start)/1e9,(unsigned long long)valid,(unsigned long long)bad,
           total*1e9/(end-start),p99/10.,peak/1000.);
}
int main(int argc,char **argv) {
    int n=argc>1?atoi(argv[1]):MAX,seconds=argc>2?atoi(argv[2]):1;
    if (n<2 || n>MAX || seconds<1 || seconds>120) return 2;
    setbuf(stdout,NULL);
    T=S;
    CHECK(!axis_randombytes(hubseed,32));
    for (int i=0;i<n;i++) {
        CHECK(!axis_randombytes(seeds[i],32));
        CHECK(!axis_randombytes(psk[i],32));
    }
    printf("peers=%d peer_bytes=%zu\n",n,sizeof(axis_dpeer));
    for (int kind=INDEX;kind<=FILTER;kind++) {
        provision(n);
        uint64_t start=now35();
        for (int i=0;i<n;i++) {
            uint64_t t=now35();
            pair_run(i,n,kind);
            times_ns[i]=now35()-t;
        }
        uint64_t elapsed=now35()-start;
        qsort(times_ns,n,sizeof *times_ns,numcmp);
        printf("%c pairs=%d bidirectional=%d substitutions=%d elapsed_s=%.3f median_us=%.1f p99_us=%.1f fails=%d\n",
               'A'+kind,n,n,n,elapsed/1e9,times_ns[n/2]/1e3,times_ns[(n*99)/100]/1e3,fails);
        if (fails) return 1;
        stress(n,kind,seconds);
        axis_device_free(&hub);
    }
    axis_wipe(psk,sizeof psk);
    axis_wipe(seeds,sizeof seeds);
    axis_wipe(hubseed,sizeof hubseed);
    axis_wipe(aes,sizeof aes);
    axis_wipe(peers,sizeof peers);
    axis_wipe(sorted,sizeof sorted);
    return fails!=0;
}
#endif
