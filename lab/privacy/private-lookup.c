// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E034/E035. Isolated comparison for arm64 and x86-64 with AES instructions.
#define ADMISSION_LIBRARY
#include "admission.c"
#undef main
#ifdef __x86_64__
#include <wmmintrin.h>
#define aes_v8_set_encrypt_key axis_aesni_set_encrypt_key
#define aes_v8_encrypt axis_aesni_encrypt
#else
#include <arm_neon.h>
#endif

enum { MAX=1024, W=16, FILTER=2, WINDOW=3 };
typedef struct { uint32_t rk[60]; int rounds; } expanded;
extern int aes_v8_set_encrypt_key(const unsigned char *,int,void *);
extern void aes_v8_encrypt(const unsigned char *,unsigned char *,const void *);
typedef struct { uint64_t alias; unsigned peer,serial; } locator;
static expanded aes[MAX];
static entry peers[MAX],sorted[MAX];
static locator slots[MAX*W];
static int variant;
static uint64_t short_id(const void *p) {
    uint64_t id;
    memcpy(&id,p,sizeof id);
    return id;
}
static void expand(expanded *out,const entry *e) {
    uint8_t k[32];
    static const char label[]="AXIS E034 filter";
    axis_hmac(k,e->key,32,label,sizeof label-1,NULL,0);
    CHECK(!aes_v8_set_encrypt_key(k,256,out));
    axis_wipe(k,sizeof k);
}
static uint64_t aes_hint(const expanded *k,const uint8_t *tag) {
    uint8_t block[16];
    aes_v8_encrypt(tag,block,k);
    uint64_t v=short_id(block);
    axis_wipe(block,sizeof block);
    return v;
}
// Evaluate every key. The final pair MAC is still mandatory.
static int find_filter(const uint8_t *input,uint64_t want,int n) {
    int found=-1,matches=0,i=0;
    for (;i+8<=n;i+=8) {
#ifdef __x86_64__
        __m128i x[8];
        for (int j=0;j<8;j++)
            x[j]=_mm_xor_si128(_mm_loadu_si128((const __m128i *)input),
                               _mm_loadu_si128((const __m128i *)aes[i+j].rk));
        for (int r=1;r<=14;r++) for (int j=0;j<8;j++) {
            __m128i k=_mm_loadu_si128((const __m128i *)&aes[i+j].rk[4*r]);
            x[j]=r==14?_mm_aesenclast_si128(x[j],k):_mm_aesenc_si128(x[j],k);
        }
        for (int j=0;j<8;j++) {
            if ((uint64_t)_mm_cvtsi128_si64(x[j])==want) { found=i+j; matches++; }
        }
#else
        uint8x16_t x[8];
        for (int j=0;j<8;j++) x[j]=vld1q_u8(input);
        for (int r=0;r<14;r++) {
            for (int j=0;j<8;j++) {
                const uint8_t *key=(const uint8_t *)aes[i+j].rk;
                x[j]=vaeseq_u8(x[j],vld1q_u8(key+16*r));
                if (r<13) x[j]=vaesmcq_u8(x[j]);
            }
        }
        for (int j=0;j<8;j++) {
            uint64_t v=vgetq_lane_u64(vreinterpretq_u64_u8(x[j]),0)^short_id(&aes[i+j].rk[56]);
            if (v==want) { found=i+j; matches++; }
        }
#endif
    }
    for (;i<n;i++) if (aes_hint(aes+i,input)==want) { found=i; matches++; }
    return matches==1?found:-1;
}
static uint64_t alias(const entry *e,unsigned serial) {
    uint8_t h[32],s[4];
    for (int j=0;j<4;j++) s[j]=(uint8_t)(serial>>(8*j));
    static const char label[]="AXIS E034 window";
    axis_hmac(h,e->key,32,label,sizeof label-1,s,4);
    uint64_t v=short_id(h);
    axis_wipe(h,sizeof h);
    return v;
}
static int bucket[2*MAX*W],link_next[MAX*W];
static unsigned floor_rx[MAX];
static void insert_slot(int i,unsigned peer,unsigned serial,int n) {
    slots[i]=(locator){alias(peers+peer,serial),peer,serial};
    int b=slots[i].alias%(2*n*W);
    link_next[i]=bucket[b];
    bucket[b]=i;
}
static int find_slot(uint64_t id,int count) {
    int hit=-1;
    for (int i=bucket[id%(2*count)];i>=0;i=link_next[i]) {
        if (slots[i].alias!=id) continue;
        if (hit>=0) return -1;
        hit=i;
    }
    return hit;
}
static void build(int n,unsigned first) {
    memset(bucket,0xff,2*n*W*sizeof *bucket);
    for (int i=0;i<n;i++) {
        floor_rx[i]=first;
        for (unsigned j=0;j<W;j++) insert_slot(i*W+(first+j)%W,i,first+j,n);
    }
}
// Retire the accepted serial and any skipped predecessors. Single writer.
static int advance(int slot,int n) {
    unsigned peer=slots[slot].peer,end=slots[slot].serial;
    if (end>UINT32_MAX-W) return 0;
    while (floor_rx[peer]<=end) {
        unsigned s=floor_rx[peer]++;
        int i=peer*W+s%W;
        int *p=&bucket[slots[i].alias%(2*n*W)];
        while (*p!=i) {
            if (*p<0) abort();
            p=&link_next[*p];
        }
        *p=link_next[i];
        insert_slot(i,peer,s+W,n);
    }
    return 1;
}
static void encode(pkt *p,const entry *e,const expanded *k,unsigned serial) {
    if (variant==FILTER) {
        policy=SCAN;
        protect(p,e);
        uint64_t id=aes_hint(k,p->m+position(p->m[0]));
        memcpy(p->m+p->len,&id,8);
        p->len+=8;
    } else {
        policy=INDEX;
        entry tmp=*e;
        uint64_t id=alias(e,serial);
        memcpy(tmp.id,&id,8);
        protect(p,&tmp);
        axis_wipe(&tmp,sizeof tmp);
    }
    CHECK(p->len<=1232);
}
// Return the matched peer. The lookup value never authorizes a message.
static int resolve(const pkt *p,int n,int *slot) {
    int off=position(p->m[0]);
    if (!off || p->len!=(size_t)off+(off==AXIS_COOKIE_LEN?24:40)) return -1;
    size_t base=p->len-8-(off==AXIS_COOKIE_LEN?16:0);
    if (axis_msg_type(p->m,base)!=p->m[0]) return -1;
    uint64_t id=short_id(p->m+p->len-8);
    int index;
    if (variant==FILTER) {
        index=find_filter(p->m+off,id,n);
        if (index<0) return -1;
    } else {
        *slot=find_slot(id,n*W);
        if (*slot<0) return -1;
        index=slots[*slot].peer;
    }
    uint8_t h[32];
    axis_hmac(h,peers[index].key,32,p->m,off,p->m+off+16,
              p->len-off-16-(variant==FILTER?8:0));
    int ok=!axis_ct_compare(h,p->m+off,16);
    axis_wipe(h,sizeof h);
    return ok?index:-1;
}
static void setup(int n) {
    for (int i=0;i<n;i++) {
        uint8_t pair[32];
        CHECK(!axis_randombytes(pair,32));
        derive(peers+i,pair,N[0].d.id.pub,N[1].d.id.pub,1);
        expand(aes+i,peers+i);
        axis_wipe(pair,sizeof pair);
    }
}
static void measure(pkt hello,int n) {
    int target=n/2,slot=-1;
    memcpy(sorted,peers,n*sizeof(entry));
    qsort(sorted,n,sizeof(entry),cmp);
    clock_t before=clock();
    build(n,0);
    double setup_ms=1000.0*(clock()-before)/CLOCKS_PER_SEC;
    printf("n=%d window_build_ms=%.3f",n,setup_ms);
    for (variant=SCAN;variant<=WINDOW;variant++) {
        pkt good=hello;
        if (variant<=INDEX) {
            policy=variant;
            protect(&good,peers+target);
            CHECK(admit(&good,sorted,n));
        } else {
            encode(&good,peers+target,aes+target,0);
            CHECK(resolve(&good,n,&slot)==target);
        }
        pkt bad=good;
        bad.m[32]^=1; // retain both tag and hint, force final verification
        int loops=variant==SCAN?16384/n:10000;
        clock_t start=clock();
        for (int i=0;i<loops;i++) {
            if (variant<=INDEX) CHECK(!admit(&bad,sorted,n));
            else CHECK(resolve(&bad,n,&slot)<0);
        }
        printf(" %c=%.3f",'A'+variant,1e6*(clock()-start)/CLOCKS_PER_SEC/loops);
    }
    // Isolate the receiver cost of preparing the next locator on a hit.
    clock_t t=clock();
    for (int i=0;i<10000;i++) CHECK(advance(target*W+i%W,n));
    printf(" D_refill=%.3f\n",1e6*(clock()-t)/CLOCKS_PER_SEC/10000);
}
static void success_cost(pkt hello) {
    // Prepare inputs before timing and visit each peer four times.
    enum { COUNT=4*MAX };
    pkt *corpus=calloc(COUNT,sizeof *corpus);
    if (!corpus) abort();
    memcpy(sorted,peers,sizeof sorted);
    qsort(sorted,MAX,sizeof(entry),cmp);
    for (variant=INDEX;variant<=WINDOW;variant++) {
        if (variant==WINDOW) build(MAX,0);
        for (int i=0;i<COUNT;i++) {
            int j=(i*617)%MAX;
            pkt *p=corpus+i;
            *p=hello;
            memcpy(p->m+4,&i,4); // synthetic unique header
            if (variant==INDEX) {
                policy=INDEX;
                protect(p,peers+j);
            } else encode(p,peers+j,aes+j,i/MAX);
        }
        clock_t t=clock();
        for (int i=0;i<COUNT;i++) {
            int slot=-1;
            if (variant==INDEX) CHECK(admit(corpus+i,sorted,MAX));
            else {
                CHECK(resolve(corpus+i,MAX,&slot)==(i*617)%MAX);
                if (variant==WINDOW) CHECK(advance(slot,MAX));
            }
        }
        printf("valid %c n=%d count=%d us=%.3f\n",'A'+variant,MAX,COUNT,
               1e6*(clock()-t)/CLOCKS_PER_SEC/COUNT);
    }
    free(corpus);
}
static entry tx,back;
static expanded sender_aes;
static unsigned cursor;
static int lose,flips;
static void protect_flight(pkt *p) {
    if (!position(axis_msg_type(p->m,p->len))) return;
    if (p->to) encode(p,&tx,&sender_aes,cursor++);
    else {
        policy=SCAN; // one peer from the initiator's pending handshake
        protect(p,&back);
    }
}
static int check_flight(pkt *p) {
    if (lose && p->m[0]==lose) { lose=0; dropped++; return 0; }
    int off=position(p->m[0]),slot=-1;
    if (!off) return 0;
    if (p->to) {
        int ix=resolve(p,MAX,&slot);
        CHECK(ix==MAX-1);
        if (ix!=MAX-1) return 0;
        if (variant==WINDOW) {
            CHECK(advance(slot,MAX));
            CHECK(resolve(p,MAX,&slot)<0);
        }
        p->len-=8;
    } else {
        policy=SCAN;
        if (!admit(p,&back,1)) return 0;
    }
    if (off==AXIS_COOKIE_LEN) p->len-=16;
    else mac16(p->m+off,N[1].d.id.mac1_key,32,p->m,off);
    return 1;
}
static int exchange(int load,int loss) {
    reset(2);
    head=tail=unknown=resets=dropped=lose_ack=0;
    delay=5;
    drop=loss==AXIS_MSG_DATA?loss:0;
    lose=drop?0:loss;
    cursor=0;
    axis_dpeer *a=know(0,1,1),*b=know(1,0,0);
    derive(&tx,a->hs.psk,N[0].d.id.pub,N[1].d.id.pub,1);
    derive(peers+MAX-1,b->hs.psk,N[0].d.id.pub,N[1].d.id.pub,1);
    derive(&back,b->hs.psk,N[1].d.id.pub,N[0].d.id.pub,1);
    expand(&sender_aes,&tx);
    expand(aes+MAX-1,peers+MAX-1);
    if (variant==WINDOW) build(MAX,0);
    N[1].under_load=load;
    wrap_control=protect_flight;
    unwrap_control=check_flight;
    send_data(0,1);
    flush(0);
    int first=-1;
    for (int t=1;t<=5300;t++) {
        T+=S/1000;
        receive(t);
        if (!(t%100)) {
            cap_q=1;
            tick(0,&spare);
            tick(1,&spare);
            cap_q=0;
        }
        if (first<0 && a->cur && b->cur) {
            first=t;
            CHECK(send_data(0,1) && send_data(1,0));
        }
        flush(t);
        if (N[0].got_data && N[1].got_data) break;
    }
    CHECK(first>0 && N[0].got_data && N[1].got_data && !resets && dropped==!!loss);
    CHECK(a->handshakes==1 && b->handshakes==1);
    return first;
}
static int numcmp(const void *a,const void *b) {
    uint64_t x=short_id(a),y=short_id(b);
    return (x>y)-(x<y);
}
static void privacy(pkt hello) {
    enum { TRIES=1024 };
    uint64_t ids[TRIES];
    int slot=-1;
    if (variant==WINDOW) build(MAX,0);
    for (int i=0;i<TRIES;i++) {
        pkt p=hello;
        CHECK(!axis_hs1_create(&peer_of(0,1)->hs,i+1,p.m));
        encode(&p,peers,aes,i);
        ids[i]=short_id(p.m+p.len-8);
        CHECK(resolve(&p,MAX,&slot)==0);
        if (variant==WINDOW) CHECK(advance(slot,MAX));
    }
    qsort(ids,TRIES,sizeof *ids,numcmp);
    for (int i=1;i<TRIES;i++) CHECK(ids[i]!=ids[i-1]);
    printf("%c fresh=%d duplicate_hints=0\n",'A'+variant,TRIES);
    if (variant==WINDOW) build(MAX,0);
    pkt p=hello;
    encode(&p,peers,aes,0);
    for (size_t i=0;i<p.len*8;i++) {
        pkt q=p;
        q.m[i/8]^=1u<<(i%8);
        CHECK(resolve(&q,MAX,&slot)<0);
        flips++;
    }
    pkt retry=hello;
    encode(&retry,peers,aes,1);
    CHECK((short_id(p.m+p.len-8)==short_id(retry.m+retry.len-8))==(variant==FILTER));
    pkt fresh=hello;
    CHECK(!axis_hs1_create(&peer_of(0,1)->hs,le32(hello.m+4),fresh.m));
    encode(&fresh,peers,aes,0);
    CHECK((short_id(p.m+p.len-8)==short_id(fresh.m+fresh.len-8))==(variant==WINDOW));
    if (variant==FILTER) {
        expanded tmp=aes[1];
        aes[1]=aes[0];
        CHECK(resolve(&p,MAX,&slot)<0);
        aes[1]=tmp;
        axis_wipe(&tmp,sizeof tmp);
        for (int i=0;i<MAX;i++) {
            pkt q=hello;
            encode(&q,peers+i,aes+i,0);
            CHECK(resolve(&q,MAX,&slot)==i);
        }
        puts("C all_1024_positions=ok duplicated_filter=drop fresh_same_sidi=new exact_retry=same");
    } else {
        CHECK(resolve(&p,MAX,&slot)==0 && advance(slot,MAX));
        CHECK(resolve(&fresh,MAX,&slot)<0);
        build(MAX,0); // restore the receiver's old snapshot
        CHECK(resolve(&p,MAX,&slot)==0);
        pkt last=hello,over=hello;
        encode(&last,peers,aes,W-1);
        encode(&over,peers,aes,W);
        CHECK(resolve(&over,MAX,&slot)<0);
        CHECK(resolve(&last,MAX,&slot)==0 && advance(slot,MAX));
        CHECK(resolve(&retry,MAX,&slot)<0 && resolve(&over,MAX,&slot)==0);
        CHECK(!memcmp(p.m+p.len-8,fresh.m+fresh.len-8,8));
        peers[1]=peers[0];
        build(MAX,0);
        CHECK(resolve(&p,MAX,&slot)<0);
        puts("D 15_skipped=ok 16_skipped=drop reordered_old=drop tx_rollback=reused rx_rollback=reaccepted duplicate_id=drop");
    }
}
#ifdef LOOKUP_LIBRARY
#define main lookup_suite_main
#endif
int main(void) {
    // Independent OpenSSL HMAC-SHA3-256 and AES-256 vector with zero admission key and zero tag.
    entry zero={0};
    uint8_t input[16]={0},expected[8]={0xac,0x79,0x19,0x12,0x81,0x66,0x28,0x9b};
    expand(aes+7,&zero);
    CHECK(aes_hint(aes+7,input)==short_id(expected));
    CHECK(find_filter(input,short_id(expected),8)==7);
    reset(2);
    know(0,1,1);
    know(1,0,0);
    send_data(0,1);
    pkt hello=Q[qh++%256];
    setup(MAX);
    int sizes[]={1,8,64,512,1024};
    for (int j=0;j<5;j++) measure(hello,sizes[j]);
    success_cost(hello);
    int losses[]={0,1,2,5,4,3};
    for (variant=FILTER;variant<=WINDOW;variant++) {
        privacy(hello);
        setup(MAX);
        for (int load=0;load<=1;load++) for (int j=0;j<5+load;j++) {
            int t=exchange(load,losses[j]);
            printf("%c load=%d loss=%d confirmation=%d\n",'A'+variant,load,losses[j],t);
        }
    }
    printf("checked_bits=%d\n",flips);
    axis_wipe(aes,sizeof aes);
    axis_wipe(&sender_aes,sizeof sender_aes);
    axis_wipe(peers,sizeof peers);
    axis_wipe(sorted,sizeof sorted);
    axis_wipe(&tx,sizeof tx);
    axis_wipe(&back,sizeof back);
    axis_wipe(slots,sizeof slots);
    reset(0);
    return fails!=0;
}
