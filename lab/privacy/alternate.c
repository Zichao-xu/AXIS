// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E025: local UDP with port changes, one handshake and up to AXIS_PATHS
// configured destinations. No discovery. Only test-owned loopback sockets.
#define main minimal_suite
#include "minimal.c"
#undef main

static void capture(void *ctx, const axis_out *o) { *(axis_out *)ctx = *o; }
enum test { PRIMARY, HELLO_ONLY, ROUTE, BUSY, RETRY, OFF_LIST, BOTH_PORTS, DUAL, FAIL_FIRST, ROTATE };
static int same(axis_endpoint a, axis_endpoint b) {
    return a.len == b.len && !memcmp(a.b, b.b, a.len);
}
static int packet(int fd, int type, uint8_t *buf, axis_endpoint *from) {
    struct pollfd f = {fd, POLLIN, 0};
    struct sockaddr_in src;
    socklen_t len = sizeof src;
    REQUIRE(poll(&f,1,3000) == 1);
    int n = (int)recvfrom(fd,buf,1500,0,(void *)&src,&len);
    REQUIRE(n > 0 && axis_msg_type(buf,n) == type);
    *from = endpoint(src);
    return n;
}
static void quiet(int fd) {
    struct pollfd f = {fd, POLLIN, 0};
    REQUIRE(poll(&f,1,0) == 0);
}
static void trial(enum test test, int count, int live) {
    profile pa = {0}, pb = {0};
    REQUIRE(!axis_randombytes(pa.seed,32) && !axis_randombytes(pb.seed,32));
    REQUIRE(!axis_randombytes(pa.pair,32));
    memcpy(pb.pair,pa.pair,32);
    axis_node_id(pa.remote,pb.seed);
    axis_node_id(pb.remote,pa.seed);
    int fd[AXIS_PATHS], rc;
    axis_endpoint ep[AXIS_PATHS] = {0}, local = {0}, other = {0}, src;
    for (int i = 0; i < count; i++) fd[i] = bind_local(&ep[i]);
    int bf = bind_local(&local), extra = bind_local(&other);
    node a,b;
    start(&a,fd[0],&pa,&local);
    start(&b,bf,&pb,NULL);
    begin(&a);
    take(&b, AXIS_MSG_HELLO,0,NULL);
    take(&a, AXIS_MSG_RESP,0,NULL);
    take(&b, AXIS_MSG_CONF,0,NULL);
    take(&a, AXIS_MSG_DATA,0,NULL);
    REQUIRE(same(b.p->ep,ep[0]));
    axis_device_free(&b.d);
    if (test == BOTH_PORTS) { close(bf); bf = extra; extra = -1; }
    a.fd = fd[live];
    start(&b,bf,&pb,&ep[0]);
    for (int i = 0; i < count; i++) REQUIRE(!axis_device_add_path(&b.d,b.p,&ep[i]));
    axis_out hello, out, follow;
    REQUIRE(!axis_device_tx(&b.d,b.p,now(),&hello) && hello.len == AXIS_HS1_LEN);
    uint8_t buf[1500];
    int copies = test == PRIMARY ? 1 : count;
    for (int i = 0; i < copies; i++) {
        put(bf,ep[i],hello.msg,hello.len);
        if (i != live && !(test >= DUAL && !i)) packet(fd[i],AXIS_MSG_HELLO,buf,&src);
    }
    if (test == PRIMARY) {
        quiet(a.fd);
        REQUIRE(!b.p->cur);
        goto done;
    }
    // First response can only choose the next control destination from this set.
    for (int round = 0; round <= (test == BUSY); round++) {
        int n = packet(a.fd,AXIS_MSG_HELLO,buf,&src);
        axis_device_control(&a.d,now(),test == BUSY,buf,n,&src,&out,&rc);
        REQUIRE(out.len);
        put(test == OFF_LIST ? extra : a.fd,out.to,out.msg,out.len);
        n = packet(bf,test == BUSY && !round ? AXIS_MSG_COOKIE : AXIS_MSG_RESP,buf,&src);
        int match = -1;
        for (int i = 0; i < count; i++) if (same(ep[i],src)) match = i;
        if (match < 0) {
            REQUIRE(test == OFF_LIST && !b.p->cur && !b.p->next);
            quiet(extra);
            goto done;
        }
        axis_device_control(&b.d,now(),0,buf,n,&src,&follow,&rc);
        REQUIRE(rc == AXIS_HS_OK && follow.len && same(b.p->ep,ep[0]) && !b.p->cur);
        if (test >= DUAL) {
            // The same A also answered at its original port. Its response arrived second.
            axis_out second;
            n = packet(fd[0],AXIS_MSG_HELLO,buf,&src);
            axis_device_control(&a.d,now(),0,buf,n,&src,&out,&rc);
            REQUIRE(out.len == AXIS_HS2_LEN);
            put(fd[0],out.to,out.msg,out.len);
            n = packet(bf,AXIS_MSG_RESP,buf,&src);
            REQUIRE(same(src,ep[0]));
            axis_device_control(&b.d,now(),0,buf,n,&src,&second,&rc);
            REQUIRE(rc == AXIS_HS_ESTATE && !second.len && !b.p->cur);
        }
        if (test == HELLO_ONLY) {
            put(bf,follow.to,follow.msg,follow.len);
            packet(fd[0],AXIS_MSG_CONF,buf,&src);
            quiet(a.fd);
            goto done;
        }
        if (test == RETRY || test >= FAIL_FIRST) {
            // Simulate lost CONF. Advance only the initiator retry timer.
            axis_out retry = {0};
            axis_device_tick(&b.d,b.p->last_sent_ns + AXIS_REKEY_TIMEOUT_NS, capture, &retry);
            REQUIRE(retry.len == follow.len && !memcmp(retry.msg,follow.msg,follow.len));
            follow = retry;
            if (test == FAIL_FIRST) {
                put(bf,ep[match],follow.msg,follow.len);
                packet(fd[live],AXIS_MSG_CONF,buf,&src); // first path now blackholes CONF
                quiet(fd[0]);
                REQUIRE(!b.p->cur);
                goto done;
            }
            if (test == ROTATE) {
                match = 0;
                live = 0;
                a.fd = fd[0];
            }
        }
        put(bf,ep[match],follow.msg,follow.len);
    }
    int n = packet(a.fd,AXIS_MSG_CONF,buf,&src);
    REQUIRE(axis_device_control(&a.d,now(),test == BUSY,buf,n,&src,&out,&rc) == a.p);
    put(a.fd,out.to,out.msg,out.len);
    take(&b,AXIS_MSG_DATA,0,NULL);
    REQUIRE(same(b.p->ep,ep[live]) && b.p->cur);
    for (int i = 0; i < 10; i++) {
        payload(&b,1,NULL);
        take(&a,AXIS_MSG_DATA,1,NULL);
        payload(&a,2,NULL);
        take(&b,AXIS_MSG_DATA,2,NULL);
    }
done:
    for (int i = 0; i < count; i++) { quiet(fd[i]); close(fd[i]); }
    quiet(bf);
    close(bf);
    if (extra >= 0) close(extra);
    axis_device_free(&a.d);
    axis_device_free(&b.d);
    axis_wipe(&pa,sizeof pa);
    axis_wipe(&pb,sizeof pb);
}

int main(void) {
    for (int t = PRIMARY; t <= ROTATE; t++) {
        int cases = 0;
        for (int n = 2; n <= AXIS_PATHS; n++) for (int i = 1; i < n; i++) {
            trial(t,n,i);
            cases++;
        }
        printf("case=%d checked=%d\n",t,cases);
    }
    return 0;
}
