// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Appended to E037 by biscuit.sh predict. All table mutations follow acceptance.
static pkt boxes38[MAX];
static void init38(int n) {
    provision(n);
    for (int i=0;i<n;i++) key38(cached38[i],peers+i);
}
static int exchange38(int i,int n) {
    pkt c=begin37(i,n);
    int fast=hit38;
    axis_out y;
    CHECK(!receive37(&hub,T,&source37,&c,0,&y) && y.len==AXIS_OVERHEAD);
    CHECK(visits==1 && finishes==1 && y.peer==hub.peers+i);
    refresh38(i,n,c.m+12);
    axis_dpeer *a=client37.peers;
    axis_buf b={y.msg,(uint32_t)y.len,sizeof y.msg};
    uint8_t status;
    CHECK(axis_open_batch(&a->next->kp,&b,1,&status)==1);
    axis_endpoint server=ep_of(1);
    axis_device_rx_ok(&client37,a,&a->next->kp,&server,T,0);
    CHECK(a->cur);
    uint8_t senderkey[32];
    key38(senderkey,&tx37);
    derive38(send38+i,senderkey,c.m+12);
    axis_wipe(senderkey,sizeof senderkey);
    boxes38[i]=c;
    if (recv38[i].present) CHECK(!memcmp(send38[i].v,recv38[i].v,16));
    data37(a->cur,hub.peers[i].cur,i);
    data37(hub.peers[i].cur,a->cur,i);
    end37();
    return fast;
}
static void clear38(void) {
    axis_wipe(recv38,sizeof recv38);
    memset(sets38,0,sizeof sets38);
}
static pkt base38[MAX];
static void measure38(int n,int path) {
    unsigned hits=0;
    calls38=0;
    int rounds=16384;
    uint64_t start=now35();
    for (int k=0;k<rounds;k++) {
        int i=k*617%n;
        pkt *p=samples+i;
        int result;
        if (path==0) result=select_peer(base38+i,n,INDEX);
        else if (path==1) result=select_peer(p,n,FILTER);
        else {
            if (path==3) p->m[M2OFF38]^=1; // unrelated marker
            if (path==4) p->m[32]^=1; // cached marker with a damaged body
            result=route38(p,n);
            hits+=hit38;
            if (path==3) p->m[M2OFF38]^=1;
            if (path==4) p->m[32]^=1;
        }
        CHECK(result==(path>=3?-1:i));
    }
    const char *names[]={"B","C","predict","miss_bad","known_bad"};
    printf(" %s_us=%.3f",names[path],(now35()-start)/1000./rounds);
    if (path==2) printf(" hits=%u/%d",hits,rounds);
    if (path>=3) CHECK(hits==0);
    if (path==3) CHECK(calls38==(unsigned)rounds);
}
static void bench38(int n) {
    init38(n);
    for (int i=0;i<n;i++) CHECK(!exchange38(i,n));
    for (int i=0;i<n;i++) {
        // Prepare an unused next HELLO for each sender, keeping the receive table fixed.
        begin37(i,n);
        end37();
        base38[i]=samples[i];
        base38[i].len-=8;
        envelope(base38+i,peers+i,aes+i,INDEX);
    }
    printf("n=%d",n);
    for (int path=0;path<5;path++) measure38(n,path);
    uint64_t start=now35();
    for (int j=0;j<16384;j++) {
        int i=j*617%n;
        refresh38(i,n,boxes38[i].m+12);
    }
    printf(" refresh_us=%.3f",(now35()-start)/16384000.);
    clear38();
    start=now35();
    for (int j=0;j<16384;j++) {
        int i=j*617%n;
        CHECK(route38(samples+i,n)==i && !hit38);
    }
    printf(" cold_us=%.3f",(now35()-start)/16384000.);
    for (int i=0;i<n;i++) CHECK(route38(samples+i,n)==i && !hit38);
    printf(" cache_loss_ok=%d failures=%d\n",n,fails);
    clear38();
    axis_wipe(cached38,sizeof cached38);
    axis_device_free(&hub);
}
static void rolling38(void) {
    init38(MAX);
    for (int round=0;round<5;round++) {
        int hits=0;
        if (round==3) clear38();
        for (int j=0;j<MAX;j++) {
            int i=(j*617+round*17)%MAX;
            if (round==2 && !(j%4)) axis_wipe(send38+i,sizeof(prediction));
            uint8_t prev[16];
            memcpy(prev,samples[i].m+M2OFF38,16);
            int fast=exchange38(i,MAX);
            if (!round || round==3 || (round==2 && !(j%4))) CHECK(!fast);
            if (round) CHECK(memcmp(prev,samples[i].m+M2OFF38,16));
            hits+=fast;
        }
        printf("round=%d fresh=%d fast=%d scan=%d failures=%d\n",round,MAX,hits,MAX-hits,fails);
    }
    clear38();
    axis_wipe(send38,sizeof send38);
    axis_wipe(cached38,sizeof cached38);
    axis_device_free(&hub);
}
static void transitions38(void) {
    init38(16);
    CHECK(!exchange38(0,16));
    CHECK(exchange38(0,16));
    pkt warm=samples[0];
    CHECK(!exchange38(1,16));
    begin37(0,16);
    CHECK(hit38);
    pkt test=samples[0];
    CHECK(memcmp(test.m+M2OFF38,warm.m+M2OFF38,16));
    for (size_t bit=0;bit<test.len*8;bit++) {
        pkt bad=test;
        bad.m[bit/8]^=1u<<(bit%8);
        CHECK(route38(&bad,16)==-1);
    }
    CHECK(route38(&test,16)==0 && hit38);
    // A wrong hint in local memory must never redirect authentication.
    int *set=sets38[short_id(test.m+M2OFF38)%16];
    forget38(1,16);
    for (int j=0;j<WAYS38;j++) if (set[j]==1) set[j]=2;
    recv38[1]=recv38[0];
    CHECK(route38(&test,16)==0 && !hit38);
    clear38();
    axis_device_free(&hub);
    init38(16);
    CHECK(route38(&test,16)==0 && !hit38);
    CHECK(route38(&test,16)==0 && !hit38);
    end37();
    CHECK(!exchange38(0,16));
    axis_wipe(send38,sizeof send38);
    CHECK(!exchange38(0,16));
    pressure38=1;
    CHECK(!exchange38(0,16));
    pressure38=0;
    CHECK(exchange38(0,16));
    // Spend the next prediction on a lost flight, then start a fresh one.
    begin37(0,16);
    CHECK(hit38);
    end37();
    CHECK(!exchange38(0,16));
    CHECK(exchange38(0,16));
    clear38();
    axis_device_free(&hub);
    axis_wipe(cached38,sizeof cached38);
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
    int sizes[]={16,64,512,1024};
    if (getenv("E038_ROLLING")) rolling38();
    else for (int j=0;j<4;j++) bench38(sizes[j]);
    transitions38();
    printf("flips=9856 transitions=warm,cold,wrong_slot,restart,cookie,loss,retry failures=%d\n",fails);
    axis_wipe(send38,sizeof send38);
    axis_wipe(psk,sizeof psk);
    axis_wipe(seeds,sizeof seeds);
    axis_wipe(hubseed,sizeof hubseed);
    axis_wipe(peers,sizeof peers);
    axis_wipe(sorted,sizeof sorted);
    axis_wipe(aes,sizeof aes);
    return fails!=0;
}
