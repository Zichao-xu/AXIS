// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E039. Principle 8: one flipped bit anywhere in a handshake message is dropped in silence.
#include "axis/device.h"
#include <assert.h>
#include <stdio.h>

enum { PEERS=16 };
static axis_endpoint left={4,{1}}, right={4,{2}};
static axis_device client,hub;
static int flips;

static void mutations(axis_device *d,const axis_endpoint *from,axis_out *o) {
    for (size_t j=0;j<8*o->len;j++,flips++) {
        axis_out reply;
        int rc;
        o->msg[j/8]^=1u<<(j%8);
        axis_device_control(d,1,1,o->msg,o->len,from,&reply,&rc);
        assert(rc && !reply.len);
        o->msg[j/8]^=1u<<(j%8);
    }
}

int main(void) {
    uint8_t seed[PEERS][32],pair[PEERS][32],responder[32],id[32],st;
    assert(!axis_randombytes(responder,32) && !axis_device_init(&hub,responder,PEERS));
    for (int i=0;i<PEERS;i++) {
        assert(!axis_randombytes(seed[i],32) && !axis_randombytes(pair[i],32));
        axis_node_id(id,seed[i]);
        assert(axis_device_add_peer(&hub,id,pair[i],NULL)==hub.peers+i);
    }
    axis_out h,k,r,c,y;
    int rc;
    assert(!axis_device_init(&client,seed[PEERS-1],1));
    axis_dpeer *a=axis_device_add_peer(&client,hub.id.pub,pair[PEERS-1],&right);
    assert(a && !axis_device_tx(&client,a,1,&h) && h.len==AXIS_HS1_LEN);
    mutations(&hub,&left,&h);
    axis_device_control(&hub,1,1,h.msg,h.len,&left,&k,&rc);
    assert(rc==AXIS_HS_ECOOKIE && k.len==AXIS_COOKIE_LEN);
    mutations(&client,&right,&k);
    axis_device_control(&client,1,0,k.msg,k.len,&right,&h,&rc);
    assert(!rc && h.len==AXIS_HS1_LEN);
    axis_device_control(&hub,1,1,h.msg,h.len,&left,&r,&rc);
    assert(!rc && r.len==AXIS_HS2_LEN);
    mutations(&client,&right,&r);
    axis_device_control(&client,1,0,r.msg,r.len,&right,&c,&rc);
    assert(!rc && c.len==AXIS_HS3_LEN && a->next);
    mutations(&hub,&left,&c);
    // The untouched messages still complete the session.
    axis_dpeer *b=axis_device_control(&hub,1,0,c.msg,c.len,&left,&y,&rc);
    assert(!rc && b==hub.peers+PEERS-1 && b->cur && y.len==AXIS_OVERHEAD);
    axis_buf buf={y.msg,(uint32_t)y.len,sizeof y.msg};
    assert(axis_open_batch(&a->next->kp,&buf,1,&st)==1);
    assert(flips==8*(AXIS_HS1_LEN+AXIS_COOKIE_LEN+AXIS_HS2_LEN+AXIS_HS3_LEN));
    axis_device_free(&client);
    axis_device_free(&hub);
    axis_wipe(pair,sizeof pair);
    axis_wipe(seed,sizeof seed);
    axis_wipe(responder,sizeof responder);
    printf("mutation: %d single-bit changes dropped in silence\n",flips);
    return 0;
}
