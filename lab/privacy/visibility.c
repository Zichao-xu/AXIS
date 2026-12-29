// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E040. Offline only. Synthetic IPv4 envelopes around real device messages.
#define main device_test_main
#include "tests/test_device.c"
#undef main
#include <assert.h>
#include <pcap/pcap.h>

enum { RUNS=256, MAX_MSGS=12 };
static void be16(uint8_t *p, unsigned x) { p[0]=x>>8; p[1]=x; }

static void record(pcap_dumper_t *dump,const pkt *m,int flow,int step,int lost) {
    uint8_t frame[1600]={0}, *ip=frame+14, *udp=ip+20;
    unsigned src=40000+flow,dst=55000;
    frame[5]=ip[19]=m->to?2:1;
    frame[11]=ip[15]=m->to?1:2;
    frame[0]=frame[6]=2;
    frame[12]=8;
    ip[0]=0x45;
    be16(ip+2,28+m->len);
    ip[8]=64;
    ip[9]=17;
    ip[12]=ip[16]=192;
    ip[14]=ip[18]=2;
    unsigned sum=0;
    for (int j=0;j<20;j+=2) sum+=ip[j]*256+ip[j+1];
    while (sum>>16) sum=(sum&65535)+(sum>>16);
    be16(ip+10,~sum);
    be16(udp,m->to?src:dst);
    be16(udp+2,m->to?dst:src);
    be16(udp+4,8+m->len);
    memcpy(udp+8,m->m,m->len);
    struct pcap_pkthdr hdr={0};
    hdr.ts.tv_sec=1000000000+flow*10+(lost && step>=3?5:0);
    hdr.ts.tv_usec=step*10000;
    hdr.caplen=hdr.len=42+m->len;
    pcap_dump((u_char *)dump,&hdr,frame);
}

static void scenario(int mode,const char *path) {
    pcap_t *pc=pcap_open_dead(DLT_EN10MB,65535);
    assert(pc);
    pcap_dumper_t *dump=pcap_dump_open(pc,path);
    assert(dump);
    uint8_t first[1500],vary[1500]={0};
    uint8_t retry[AXIS_HS1_LEN],retry_vary[AXIS_HS1_LEN]={0};
    int shape[MAX_MSGS]={0},count=0,same=0,repeat=0;
    for (int i=0;i<RUNS;i++) {
        reset(2);
        uint8_t secret[32];
        assert(!axis_randombytes(secret,sizeof secret));
        assert(axis_device_add_peer(&N[0].d,N[1].d.id.pub,secret,&N[1].ep));
        assert(axis_device_add_peer(&N[1].d,N[0].d.id.pub,secret,NULL));
        axis_wipe(secret,sizeof secret);
        N[1].under_load=mode==1;
        if (mode==2) N[1].drop_type=AXIS_MSG_CONF;
        send_data(0,1);
        deliver();
        if (mode==2) {
            assert(!peer_of(0,1)->cur && !peer_of(1,0)->cur);
            T+=AXIS_REKEY_TIMEOUT_NS;
            axis_out o;
            tick(0,&o);
            emit(0,&o);
            deliver();
            assert(qt>=4);
            repeat+=Q[2].len==Q[3].len && !memcmp(Q[2].m,Q[3].m,Q[2].len);
        }
        assert(peer_of(0,1)->cur && peer_of(1,0)->cur);
        assert(send_data(0,1) && send_data(1,0));
        deliver();
        assert(N[0].got_data==1 && N[1].got_data==1 && qt<=MAX_MSGS);
        assert(Q[0].len==AXIS_HS1_LEN);
        if (mode==1) {
            assert(qt>=3 && Q[1].m[0]==AXIS_MSG_COOKIE);
            assert(Q[2].len==AXIS_HS1_LEN && Q[2].m[0]==AXIS_MSG_HELLO);
            assert(!memcmp(Q[0].m,Q[2].m,AXIS_HS1_MAC1));
            assert(memcmp(Q[0].m+AXIS_HS1_MAC1+16,Q[2].m+AXIS_HS1_MAC1+16,16));
            if (!i) memcpy(retry,Q[2].m,sizeof retry);
            for (size_t j=0;j<sizeof retry;j++) retry_vary[j]|=retry[j]^Q[2].m[j];
        }
        if (!i) { memcpy(first,Q[0].m,Q[0].len); count=qt; }
        for (size_t j=0;j<Q[0].len;j++) vary[j]|=first[j]^Q[0].m[j];
        int match=count==qt;
        for (int j=0;j<qt;j++) {
            int length=(Q[j].to?1:-1)*(int)Q[j].len;
            if (!i) shape[j]=length;
            match&=shape[j]==length;
            record(dump,Q+j,i,j,mode==2);
        }
        same+=match;
    }
    unsigned fixed=0;
    for (int j=0;j<AXIS_HS1_LEN;j++) {
        int empty_cookie=j>=AXIS_HS1_MAC1+16 && j<AXIS_HS1_MAC1+32;
        assert((!vary[j])==(j<4 || empty_cookie));
        if (empty_cookie) assert(first[j]==0);
        if (mode==1) assert((!retry_vary[j])==(j<4));
        fixed+=!vary[j];
    }
    if (mode==1)
        printf("version=%d cookie_retries=%d fixed_retry_bytes=4 unchanged_body_bytes=%d\n",
               AXIS_PROTOCOL_VERSION,RUNS,AXIS_HS1_MAC1);
    printf("version=%d scenario=%s runs=%d shape_matches=%d fixed_hello_bytes=%u identical_CONF_retries=%d lengths=",
           AXIS_PROTOCOL_VERSION,path,RUNS,same,fixed,repeat);
    for (int j=0;j<count;j++) printf("%s%+d",j?" ":"",shape[j]);
    puts("");
    assert(!pcap_dump_flush(dump));
    pcap_dump_close(dump);
    pcap_close(pc);
}
int main(void) {
    scenario(0,"normal.pcap");
    scenario(1,"pressure.pcap");
    scenario(2,"loss.pcap");
    reset(0);
    return fails!=0;
}
