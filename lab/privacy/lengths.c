// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E040. Offline corpus statistics only. No payload inspection or endpoint output.
#include <pcap/pcap.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>

typedef struct { uint8_t a[18],b[18]; unsigned seq,len; } item;
static unsigned be(const uint8_t *p) { return p[0]*256u+p[1]; }
static int order(const void *x,const void *y) {
    const item *a=x,*b=y;
    int diff=memcmp(a->a,b->a,18);
    if (!diff) diff=memcmp(a->b,b->b,18);
    if (!diff) diff=(a->seq>b->seq)-(a->seq<b->seq);
    return diff;
}
static int read_item(item *out,const uint8_t *p,unsigned n,int link) {
    unsigned off;
    if (link==DLT_PPI) {
        if (n<8 || p[0]!=0) return 0;
        unsigned skip=p[2]+256u*p[3];
        if (skip<8 || skip>n || p[5] || p[6] || p[7]) return 0;
        link=p[4];
        p+=skip;
        n-=skip;
    }
    if (link==DLT_EN10MB || link==DLT_LINUX_SLL) {
        off=link==DLT_EN10MB?14:16;
        if (n<off) return 0;
        unsigned type=be(p+off-2);
        while ((type==0x8100 || type==0x88a8) && n>=off+4) {
            off+=4;
            type=be(p+off-2);
        }
        if (type!=0x800 && type!=0x86dd) return 0;
    } else if (link==DLT_RAW || link==DLT_IPV4 || link==DLT_IPV6) off=0;
    else if (link==DLT_NULL || link==DLT_LOOP) off=4;
    else if (link==DLT_C_HDLC) {
        if (n<4 || (be(p+2)!=0x800 && be(p+2)!=0x86dd)) return 0;
        off=4;
    } else if (link==DLT_PPP) {
        if (n<4) return 0;
        off=(p[0]==255 && p[1]==3)?2:0;
        unsigned width=p[off]&1?1:2;
        unsigned proto=width==1?p[off]:be(p+off);
        if (proto!=0x21 && proto!=0x57) return 0;
        off+=width;
    }
    else return -1;
    if (n<off+20) return 0;
    p+=off;
    n-=off;
    unsigned ih,sz;
    uint8_t x[18]={0},y[18]={0};
    if (p[0]>>4==4) {
        ih=(p[0]&15)*4;
        sz=be(p+2);
        if (ih<20 || p[9]!=17 || (be(p+6)&0x3fff)) return 0;
        x[10]=x[11]=y[10]=y[11]=255;
        memcpy(x+12,p+12,4); memcpy(y+12,p+16,4);
    } else if (p[0]>>4==6 && n>=40 && p[6]==17) {
        ih=40;
        sz=be(p+4)+40;
        memcpy(x,p+8,16); memcpy(y,p+24,16);
    } else return 0;
    if (n<sz || sz<ih+8 || be(p+ih+4)!=sz-ih) return 0;
    memcpy(x+16,p+ih,2); memcpy(y+16,p+ih+2,2);
    int swap=memcmp(x,y,18)>0;
    memcpy(out->a,swap?y:x,18); memcpy(out->b,swap?x:y,18);
    out->len=sz-ih-8;
    return 1;
}
int main(int argc,char **argv) {
    static unsigned failed=0,unsupported=0,empty=0,used=0,packets=0,flows=0,any[65536]={0},first[65536]={0};
    for (int i=1;i<argc;i++) {
        char error[PCAP_ERRBUF_SIZE];
        pcap_t *fp=pcap_open_offline(argv[i],error);
        if (!fp) {failed++;continue;}
        item *items=NULL;
        size_t cap=0;
        unsigned count=0;
        const uint8_t *p;
        struct pcap_pkthdr *h;
        int status,ok=0;
        while ((status=pcap_next_ex(fp,&h,&p))==1) {
            item m;
            ok=read_item(&m,p,h->caplen,pcap_datalink(fp));
            if (ok<0) break;
            if (!ok) continue;
            if (count==cap) {
                cap=cap?2*cap:256;
                items=realloc(items,cap*sizeof *items);
                if (!items) abort();
            }
            m.seq=count;
            items[count++]=m;
        }
        pcap_close(fp);
        if (ok<0) unsupported++;
        else if (status!=-2) failed++;
        else if (!count) empty++;
        else {
            used++;
            qsort(items,count,sizeof *items,order);
            for (unsigned j=0;j<count;j++) {
                const item *m=items+j;
                packets++; any[m->len]++;
                if (!j || memcmp(m[-1].a,m->a,18) || memcmp(m[-1].b,m->b,18)) {
                    flows++; first[m->len]++;
                }
            }
        }
        free(items);
    }
    printf("files=%d used=%u no_eligible=%u unsupported=%u read_errors=%u packets=%u flows=%u\n",
           argc-1,used,empty,unsupported,failed,packets,flows);
    for (unsigned n=1;n<=1232;n++)
        if (n==148 || n==1200 || n==1224 || n==1232)
            printf("udp_payload=%u packets=%u first=%u\n",n,any[n],first[n]);
    return 0;
}
