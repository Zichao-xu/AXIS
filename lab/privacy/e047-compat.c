// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E051. Build separately against each wire. Exchange only synthetic test bytes.
#include <stdio.h>
#include <stdlib.h>
#include "axis/device.h"
#include "../platform/kernel/kcore.c"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"compat line %d: %s\n",__LINE__,#x); exit(1); } } while (0)
extern int (*axis_test_rng)(uint8_t *,size_t);
static int draw(uint8_t *p,size_t n) {
    static unsigned i;
    while (n--) *p++=(uint8_t)++i;
    return 0;
}
static axis_endpoint ep={4,{1}};
static axis_device a,b;
static void emit(const axis_out *o,int type) {
    CHECK(o->len<=AXIS_KIF_DATA_MAX && axis_msg_type(o->msg,o->len)==type);
    uint16_t n=(uint16_t)o->len;
    CHECK(fwrite(&n,sizeof n,1,stdout)==1 && fwrite(o->msg,1,n,stdout)==n);
}
static void generate(void) {
    axis_kif_dev setup={.version=AXIS_KIF_VERSION};
    CHECK(fwrite(&setup,sizeof setup,1,stdout)==1);
    axis_dpeer *p=a.peers;
    axis_out x,y;
    int rc;
    CHECK(!axis_device_tx(&a,p,1,&x));
    emit(&x,AXIS_MSG_HELLO);
    axis_device_control(&b,1,1,x.msg,x.len,&ep,&y,&rc);
    CHECK(rc==AXIS_HS_ECOOKIE);
    emit(&y,AXIS_MSG_COOKIE);
    axis_device_control(&a,1,0,y.msg,y.len,&ep,&x,&rc);
    CHECK(!rc);
    emit(&x,AXIS_MSG_HELLO);
    axis_device_control(&b,1,1,x.msg,x.len,&ep,&y,&rc);
    CHECK(!rc);
    emit(&y,AXIS_MSG_RESP);
    axis_device_control(&a,1,0,y.msg,y.len,&ep,&x,&rc);
    CHECK(!rc);
    emit(&x,AXIS_MSG_CONF);
    CHECK(axis_device_control(&b,1,0,x.msg,x.len,&ep,&y,&rc)==b.peers && !rc);
    emit(&y,AXIS_MSG_DATA);
    axis_buf ack={y.msg,(uint32_t)y.len,sizeof y.msg};
    uint8_t ok;
    CHECK(p->next && axis_open_batch(&p->next->kp,&ack,1,&ok)==1);
    axis_device_unknown(&b,42,&ep,2,&x);
    emit(&x,AXIS_MSG_RESET);
}
static unsigned events;
#if AXIS_KIF_VERSION == 248
#define SOURCE const axis_kif_ep *from
#define FROM .from={.port=1}
#else // the historical control's drivers took an IPv4 address and a port
#define SOURCE uint32_t src,uint16_t port
#define FROM .src=1,.sport=1
#endif
static void event(int kind,uint32_t ix,SOURCE,const void *data,uint32_t len) {
    events++;
}
static void receive(int same) {
    static kc k;
    test_event=event;
    axis_kif_dev setup;
    CHECK(fread(&setup,sizeof setup,1,stdin)==1);
    CHECK(kc_cmd(&k,AXIS_KIF_SET_DEV,&setup,sizeof setup,NULL,NULL)==(same?0:-KC_EINVAL));
    if (!same) {
        setup.port=1; // host adapter aborts on any attempt to bind
        CHECK(kc_cmd(&k,AXIS_KIF_SET_DEV,&setup,sizeof setup,NULL,NULL)==-KC_EINVAL);
    }
    unsigned seen=0;
    for(int i=0;i<7;i++) {
        uint8_t w[AXIS_KIF_DATA_MAX];
        uint16_t n;
        CHECK(fread(&n,sizeof n,1,stdin)==1 && n>=4 && n<=sizeof w && fread(w,1,n,stdin)==n);
        CHECK(w[0]>=1 && w[0]<=6 && (w[1]==AXIS_PROTOCOL_VERSION)==same);
        seen|=1u<<w[0];
        CHECK(axis_msg_type(w,n)==(same?w[0]:-1));
        if (same) continue;
        for(int busy=0;busy<=1;busy++) {
            axis_out out;
            int rc;
            CHECK(!axis_device_control(&b,2,busy,w,n,&ep,&out,&rc));
            CHECK(!out.len && rc==AXIS_HS_EFORMAT);
        }
        kc_rx r={FROM,.w=w,.len=n};
        kc_open(&k,0,&r,1);
        CHECK(r.verdict==KC_RX_BAD && !events);
    }
    CHECK(seen==126 && getchar()==EOF && !ferror(stdin));
    printf("wire=%d kif=%d input_kif=%u frames=7 %s\n",AXIS_PROTOCOL_VERSION,
           AXIS_KIF_VERSION,setup.version,same?"accepted":"silent");
}
int main(int argc,char **argv) {
    axis_test_rng=draw;
    CHECK(!axis_device_init(&a,(uint8_t[32]){1},1) && !axis_device_init(&b,(uint8_t[32]){2},1));
    uint8_t pair[32]={3};
    CHECK(axis_device_add_peer(&a,b.id.pub,pair,&ep) && axis_device_add_peer(&b,a.id.pub,pair,NULL));
    if (argc==1) generate();
    else receive(!strcmp(argv[1],"same"));
    axis_device_free(&a);
    axis_device_free(&b);
    return 0;
}
