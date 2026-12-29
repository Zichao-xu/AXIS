// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// An IPv4 loopback forwarder remaps only the externally visible source.
// All sockets are test-owned. Replay identical wire bytes to independent
// userspace and host-compiled kcore receive contexts.
#define main minimal_main
#include "minimal.c"
#undef main
#include "../../platform/kernel/kcore.c"

static int read_udp(int fd, uint8_t *buf, axis_endpoint *from) {
    struct pollfd f = {fd,POLLIN,0};
    struct sockaddr_in src;
    socklen_t len = sizeof src;
    REQUIRE(poll(&f,1,1000)==1);
    ssize_t n = recvfrom(fd,buf,1500,0,(void *)&src,&len);
    REQUIRE(n>0);
    *from = endpoint(src);
    return (int)n;
}
static int same_ep(axis_endpoint a,axis_endpoint b) {
    return a.len==b.len && !memcmp(a.b,b.b,a.len);
}
static axis_kif_ep mapped(axis_endpoint e) { // address and port of minimal.c's IPv4 form
    axis_kif_ep o={.addr={[10]=0xff,0xff}};
    memcpy(o.addr+12,e.b,4);
    memcpy(&o.port,e.b+4,2);
    return o;
}
static int kernel_at(kc *k,const axis_kif_ep *want) {
    axis_kif_ep e;
    return kc_peer_ep(k,0,&e) && !memcmp(&e,want,sizeof e);
}
enum kind { BUSINESS, OTHER_LANE, EMPTY_PACKET, TOKEN, PROBE, ACK, BAD_TAG, REPLAY };
static void test(int kind) {
    int fd[6];
    axis_endpoint ep[6] = {0};
    for (int i=0;i<6;i++) fd[i]=bind_local(&ep[i]);
    // 0=A, 1=B, 2=inside gateway, 3=old mapping, 4=new mapping, 5=auxiliary port.
    profile a={0}, b={0};
    REQUIRE(!axis_randombytes(a.seed,32) && !axis_randombytes(b.seed,32));
    REQUIRE(!axis_randombytes(a.pair,32));
    memcpy(b.pair,a.pair,32);
    axis_node_id(a.remote,b.seed);
    axis_node_id(b.remote,a.seed);
    node x,y;
    start(&x,fd[0],&a,&ep[2]);
    start(&y,fd[1],&b,NULL);
    uint8_t buf[1500], copy[1500], rx[1500];
    axis_endpoint from;
    begin(&x);
    for (int i=0;i<4;i++) {
        int n=read_udp(fd[i%2?3:2],buf,&from);
        put(fd[i%2?2:3],ep[i%2?0:1],buf,n);
        int type[]={AXIS_MSG_HELLO,AXIS_MSG_RESP,AXIS_MSG_CONF,AXIS_MSG_DATA};
        take(i%2?&x:&y,type[i],0,NULL);
    }
    REQUIRE(same_ep(y.p->ep,ep[3]));
    // Duplicate the authenticated receive context at the start of this test.
    kc k={0};
    kc_kp shadow={0};
    axis_slot *slot=y.p->cur;
    memcpy(&shadow.kp,&slot->kp,sizeof shadow.kp);
    axis_aead cpu;
    axis_aead_copy(&cpu,&slot->kp.rx);
    shadow.rx=&cpu;
    k.peer[0].key[0]=&shadow;
    k.peer[0].naip=1; // allow the local synthetic IPv4 packet
    axis_kif_ep old=mapped(ep[3]), new=mapped(ep[4]);
    REQUIRE(ep_put(&k.peer[0].ep,&old));
    memset(buf,0,sizeof buf);
    uint8_t *pl=buf+AXIS_HDR_LEN;
    pl[0]=0x45; pl[3]=20;
    int size=20;
    if (kind==EMPTY_PACKET) size=0;
    if (kind>=TOKEN && kind<=ACK) {
        pl[0]=0; pl[1]=kind-TOKEN+1; size=kind==TOKEN?18:10;
    }
    axis_buf out={buf,(uint32_t)size,sizeof buf};
    axis_keypair *tx=&x.p->cur->kp;
    REQUIRE(axis_seal_batch_on(tx,&tx->tx,kind==OTHER_LANE,&out,1)==1);
    if (kind==BAD_TAG) buf[out.len-1]^=1;
    for (int i=kind==REPLAY?3:4;i<=4;i++) {
        put(fd[0],x.p->ep,buf,out.len);
        int n=read_udp(fd[2],rx,&from);
        REQUIRE(same_ep(from,ep[0]));
        int port = kind==OTHER_LANE ? 5 : i;
        put(fd[port],ep[1],rx,n);
        n=read_udp(fd[1],rx,&from);
        REQUIRE(same_ep(from,ep[port]));
        memcpy(copy,rx,n);
        kc_rx r={.w=copy,.len=(uint32_t)n,.from=mapped(from)};
        kc_open(&k,0,&r,1);
        uint8_t st;
        axis_buf in={rx,(uint32_t)n,sizeof rx};
        int valid=axis_open_batch(&slot->kp,&in,1,&st)==1;
        REQUIRE(valid==(kind!=BAD_TAG && !(kind==REPLAY && i==4)));
        REQUIRE(valid==(r.verdict==KC_RX_DELIVER || r.verdict==KC_RX_TAKEN));
        if (valid) {
            int frame=axis_is_frame(rx+AXIS_HDR_LEN,in.len);
            if (frame) {
                axis_out reply;
                axis_device_frame(&y.d,y.p,&slot->kp,rx+AXIS_HDR_LEN,in.len,&from,now(),&reply);
            }
            axis_device_rx_ok(&y.d,y.p,&slot->kp,frame || rx[15] ? NULL : &from,now(),in.len && !frame);
        }
    }
    int user=same_ep(y.p->ep,ep[4]), kernel=kernel_at(&k,&new);
    REQUIRE(user || same_ep(y.p->ep,ep[3]));
    REQUIRE(kernel || kernel_at(&k,&old));
    REQUIRE(user==(kind==BUSINESS || kind==EMPTY_PACKET));
    REQUIRE(kernel==user);
    payload(&y,2,NULL);
    int n=read_udp(fd[user?4:3],rx,&from);
    if (user) {
        put(fd[2],ep[0],rx,n);
        take(&x,AXIS_MSG_DATA,2,NULL);
    }
    if (kind==OTHER_LANE) {
        // A single ordinary empty DATA uses the same key and fresh lane-0
        // sequence number. No address or notification is supplied to A.
        out.len=0;
        REQUIRE(axis_seal_batch(tx,&out,1)==1 && out.len==AXIS_OVERHEAD);
        put(fd[0],x.p->ep,buf,out.len);
        n=read_udp(fd[2],rx,&from);
        REQUIRE(same_ep(from,ep[0]));
        put(fd[4],ep[1],rx,n);
        memcpy(copy,rx,n);
        kc_rx r={.w=copy,.len=(uint32_t)n,.from=new};
        kc_open(&k,0,&r,1);
        REQUIRE(r.verdict==KC_RX_TAKEN && kernel_at(&k,&new));
        take(&y,AXIS_MSG_DATA,0,NULL);
        REQUIRE(same_ep(y.p->ep,ep[4]));
        payload(&y,3,NULL);
        n=read_udp(fd[4],rx,&from);
        put(fd[2],ep[0],rx,n);
        take(&x,AXIS_MSG_DATA,3,NULL);
    }
    axis_aead_wipe(&cpu);
    axis_keypair_wipe(&shadow.kp);
    axis_device_free(&x.d);
    axis_device_free(&y.d);
    axis_wipe(&a,sizeof a);
    axis_wipe(&b,sizeof b);
    for (int i=0;i<6;i++) close(fd[i]);
}
int main(void) {
    for (int kind=BUSINESS;kind<=REPLAY;kind++)
        for (int run=0;run<10;run++) test(kind);
    puts("80 loopback trials: only lane-0 business and empty packets moved either endpoint");
    puts("10/10 lane 1 trials recovered the return path after one additional empty lane-0 DATA");
    return 0;
}
