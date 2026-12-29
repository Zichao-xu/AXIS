// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E039. Linked only with the isolated size trials.
#include "axis/device.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static uint64_t ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static axis_endpoint left={4,{1}}, right={4,{2}};
static axis_device client,hub;

static void mutations(axis_device *d, const axis_endpoint *from, axis_out *o) {
    for (size_t j=0;j<8*o->len;j++) {
        axis_out reply;
        int rc;
        o->msg[j/8]^=1u<<(j%8);
        axis_device_control(d,1,1,o->msg,o->len,from,&reply,&rc);
        assert(rc && !reply.len);
        o->msg[j/8]^=1u<<(j%8);
    }
}

static void trial(int n) {
    static uint8_t seeds[1024][32], pairs[1024][32], responder[32];
    assert(!axis_randombytes(responder,32) && !axis_device_init(&hub,responder,n));
    for (int i=0;i<n;i++) {
        uint8_t id[32];
        assert(!axis_randombytes(seeds[i],32) && !axis_randombytes(pairs[i],32));
        axis_node_id(id,seeds[i]);
        assert(axis_device_add_peer(&hub,id,pairs[i],NULL)==hub.peers+i);
    }
    double us=0;
    for (int i=0;i<n;i++) {
        axis_out h,r,c,k,y;
        int rc;
        assert(!axis_device_init(&client,seeds[i],1));
        axis_dpeer *a=axis_device_add_peer(&client,hub.id.pub,pairs[i],&right);
        assert(a && !axis_device_tx(&client,a,1,&h) && h.len==1232);
        if (!i && n==16) {
            mutations(&hub,&left,&h);
            axis_device_control(&hub,1,1,h.msg,h.len,&left,&k,&rc);
            assert(rc==AXIS_HS_ECOOKIE && k.len==64);
            mutations(&client,&right,&k);
            axis_device_control(&client,1,0,k.msg,k.len,&right,&h,&rc);
            assert(!rc && h.len==1232);
        }
        if (i==n-1) {
            h.msg[32]^=1;
            uint64_t t=ns();
            for (int j=0;j<16384;j++) {
                axis_device_control(&hub,1,1,h.msg,h.len,&left,&r,&rc);
                assert(rc==AXIS_HS_EMAC1 && !r.len);
            }
            us=(ns()-t)/16384000.;
            h.msg[32]^=1;
        }
        axis_device_control(&hub,1,!i && n==16,h.msg,h.len,&left,&r,&rc);
        assert(!rc && r.len==1196);
        if (!i && n==16) mutations(&client,&right,&r);
        axis_device_control(&client,1,0,r.msg,r.len,&right,&c,&rc);
        assert(!rc && c.len==140 && a->next);
        if (!i && n==16) mutations(&hub,&left,&c);
        axis_dpeer *b=axis_device_control(&hub,1,0,c.msg,c.len,&left,&y,&rc);
        assert(!rc && b==hub.peers+i && b->cur && y.len==AXIS_OVERHEAD);
        uint8_t st;
        axis_buf buf={y.msg,(uint32_t)y.len,sizeof y.msg};
        assert(axis_open_batch(&a->next->kp,&buf,1,&st)==1);
        axis_device_rx_ok(&client,a,&a->next->kp,&right,1,0);
        assert(a->cur);
        axis_device_free(&client);
    }
    printf("pairs=%d rejected_us=%.3f mutations=%d\n",n,us,n==16?8*(1232+64+1196+140):0);
    axis_device_free(&hub);
    axis_wipe(pairs,sizeof pairs);
    axis_wipe(seeds,sizeof seeds);
    axis_wipe(responder,sizeof responder);
}

int main(void) {
    printf("peer=%zu device=%zu\n",sizeof(axis_dpeer),sizeof(axis_device));
    trial(1); trial(16); trial(64); trial(512); trial(1024);
    return 0;
}
