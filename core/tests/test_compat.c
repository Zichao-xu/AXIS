// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E051, D013. The driver refuses another interface version before bind. The engine and the
// driver drop every other wire version in silence.
#include <stdio.h>
#include <stdlib.h>
#include "axis/device.h"
#include "../../platform/kernel/kcore.c"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"compat line %d: %s\n",__LINE__,#x); exit(1); } } while (0)

static axis_endpoint ep={4,{1}};
static axis_device a,b;
static kc k;
static unsigned events,seen;
static void event(int kind,uint32_t ix,const axis_kif_ep *from,const void *data,uint32_t len) { events++; }

static void other_versions(const axis_out *o,int type) {
    CHECK(axis_msg_type(o->msg,o->len)==type);
    seen|=1u<<type;
    uint8_t w[AXIS_KIF_DATA_MAX];
    CHECK(o->len<=sizeof w);
    for (int v=0;v<256;v++) {
        if (v==AXIS_PROTOCOL_VERSION) continue;
        memcpy(w,o->msg,o->len);
        w[1]=(uint8_t)v;
        CHECK(axis_msg_type(w,o->len)==-1);
        for (int busy=0;busy<2;busy++) {
            axis_out out;
            int rc;
            CHECK(!axis_device_control(&b,2,busy,w,o->len,&ep,&out,&rc));
            CHECK(!out.len && rc==AXIS_HS_EFORMAT);
        }
        kc_rx r={.from={.port=1},.w=w,.len=(uint32_t)o->len};
        kc_open(&k,0,&r,1);
        CHECK(r.verdict==KC_RX_BAD && !events);
    }
}

int main(void) {
    test_event=event;
    const uint32_t other[]={0,AXIS_KIF_VERSION-1,AXIS_KIF_VERSION+1,UINT32_MAX};
    for (size_t i=0;i<sizeof other/sizeof *other;i++) {
        // With a port the host adapter aborts on any attempt to bind.
        axis_kif_dev d={.version=other[i],.port=1};
        CHECK(kc_cmd(&k,AXIS_KIF_SET_DEV,&d,sizeof d,NULL,NULL)==-KC_EINVAL);
    }
    axis_kif_dev own={.version=AXIS_KIF_VERSION};
    CHECK(!kc_cmd(&k,AXIS_KIF_SET_DEV,&own,sizeof own,NULL,NULL));

    uint8_t pair[32]={3};
    CHECK(!axis_device_init(&a,(uint8_t[32]){1},1) && !axis_device_init(&b,(uint8_t[32]){2},1));
    axis_dpeer *p=axis_device_add_peer(&a,b.id.pub,pair,&ep);
    CHECK(p && axis_device_add_peer(&b,a.id.pub,pair,NULL));
    axis_out x,y;
    int rc;
    CHECK(!axis_device_tx(&a,p,1,&x));
    other_versions(&x,AXIS_MSG_HELLO);
    axis_device_control(&b,1,1,x.msg,x.len,&ep,&y,&rc);
    CHECK(rc==AXIS_HS_ECOOKIE);
    other_versions(&y,AXIS_MSG_COOKIE);
    axis_device_control(&a,1,0,y.msg,y.len,&ep,&x,&rc);
    CHECK(!rc);
    axis_device_control(&b,1,1,x.msg,x.len,&ep,&y,&rc);
    CHECK(!rc);
    other_versions(&y,AXIS_MSG_RESP);
    axis_device_control(&a,1,0,y.msg,y.len,&ep,&x,&rc);
    CHECK(!rc);
    other_versions(&x,AXIS_MSG_CONF);
    CHECK(axis_device_control(&b,1,0,x.msg,x.len,&ep,&y,&rc)==b.peers && !rc);
    other_versions(&y,AXIS_MSG_DATA);
    axis_device_unknown(&b,42,&ep,2,&x);
    other_versions(&x,AXIS_MSG_RESET);
    CHECK(seen==126); // all six message types
    axis_device_free(&a);
    axis_device_free(&b);
    printf("compat: interface %d and wire %d accept no other version\n",AXIS_KIF_VERSION,AXIS_PROTOCOL_VERSION);
    return 0;
}
