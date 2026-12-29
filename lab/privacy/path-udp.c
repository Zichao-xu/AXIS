// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E031. Only ephemeral loopback sockets owned by this fixture.
#define PATH_CONTROLS
#include "path-proof.c"
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>

#define MUST(x) do { if (!(x)) { perror(#x); exit(1); } } while(0)
static axis_endpoint tuple(struct sockaddr_in a) {
    axis_endpoint ep={.len=6};
    memcpy(ep.b,&a.sin_addr,4);
    memcpy(ep.b+4,&a.sin_port,2);
    return ep;
}
static int local(struct sockaddr_in *addr) {
    int fd=socket(AF_INET,SOCK_DGRAM,0);
    MUST(fd>=0);
    MUST(!bind(fd,(void *)addr,sizeof *addr));
    socklen_t len=sizeof *addr;
    MUST(!getsockname(fd,(void *)addr,&len));
    return fd;
}
static pkt cross(int src,int dst,struct sockaddr_in addr,const void *bytes,size_t len,int to) {
    MUST(sendto(src,bytes,len,0,(void *)&addr,sizeof addr)==(ssize_t)len);
    struct pollfd wait={dst,POLLIN,0};
    MUST(poll(&wait,1,1000)==1);
    struct sockaddr_in from;
    socklen_t n=sizeof from;
    pkt p={.to=to,.len=len};
    MUST(recvfrom(dst,p.m,sizeof p.m,0,(void *)&from,&n)==(ssize_t)len);
    p.from=tuple(from);
    return p;
}
static axis_out process(pkt p) {
    axis_out o={0};
    if (p.to && !verify(&p)) return o;
    int rc;
    axis_device_control(&N[p.to].d,T,0,p.m,p.len,&p.from,&o,&rc);
    return o;
}
static void deliver_udp(pkt p) {
    CHECK(qh==qt);
    Q[qt++%256]=p;
    deliver();
}
static void one(void) {
    reset(2);
    int fd[4];
    struct sockaddr_in addr[4]={0};
    for (int i=0;i<4;i++) {
        addr[i].sin_family=AF_INET;
        addr[i].sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        fd[i]=local(&addr[i]);
    }
    N[0].ep=tuple(addr[0]);
    N[1].ep=tuple(addr[1]);
    axis_dpeer *a=know(0,1,0);
    set_ep(a,&N[1].ep);
    know(1,0,0);
    send_data(0,1);
    deliver();
    settle();
    CHECK(a->cur && a->cur->have_token);
    restart_node(1,0);
    hint=N[0].ep=tuple(addr[2]);
    axis_out o={0};
    initiate(&N[0].d,a,T,&o);
    pkt hello={0};
    for (int f=0;f<2;f++) {
        CHECK(o.len==(f?AXIS_HS3_LEN:AXIS_HS1_LEN));
        pkt p={.len=o.len,.to=1};
        memcpy(p.m,o.msg,p.len);
        seal_control(&p);
        if (!f) hello=p;
        for (int i=0;i<2;i++) {
            int k=i?3:0;
            pkt copy=cross(fd[k],fd[1],addr[1],p.m,p.len,1);
            CHECK(!process(copy).len && !peer_of(1,0)->cur);
        }
        pkt original=cross(fd[2],fd[1],addr[1],p.m,p.len,1);
        o=process(original);
        CHECK(o.len==(f?AXIS_OVERHEAD:AXIS_HS2_LEN));
        pkt back=cross(fd[1],fd[2],addr[2],o.msg,o.len,0);
        if (!f) o=process(back);
        else deliver_udp(back);
    }
    CHECK(a->cur && !a->conf_pending && eq(&peer_of(1,0)->ep,&hint));
    for (int i=0;i<2;i++) {
        int src=i?1:2, dst=i?2:1;
        CHECK(send_data(i,1-i));
        pkt p=Q[qh++%256];
        deliver_udp(cross(fd[src],fd[dst],addr[dst],p.m,p.len,1-i));
        CHECK(N[1-i].got_data==1);
    }
    // Also retain a fresh packet that B has never seen. Even an ideal
    // cache of every prior HELLO could not reject it as a duplicate.
    axis_out fresh={0};
    initiate(&N[0].d,a,T,&fresh);
    CHECK(fresh.len==AXIS_HS1_LEN);
    pkt unseen={.to=1,.len=fresh.len};
    memcpy(unseen.m,fresh.msg,fresh.len);
    seal_control(&unseen);
    CHECK(memcmp(unseen.m,hello.m,hello.len)!=0);
    // Reassign the exact former socket address to a new socket.
    close(fd[2]);
    fd[2]=local(&addr[2]);
    for (int i=0;i<2;i++) {
        restart_node(1,0);
        pkt *saved=i?&unseen:&hello;
        pkt replay=cross(fd[2],fd[1],addr[1],saved->m,saved->len,1);
        axis_out response=process(replay);
        CHECK(response.len==AXIS_HS2_LEN && !peer_of(1,0)->cur);
        pkt returned=cross(fd[1],fd[2],addr[2],response.msg,response.len,0);
        CHECK(axis_msg_type(returned.m,returned.len)==AXIS_MSG_RESP);
    }
    for (int i=0;i<4;i++) close(fd[i]);
}
int main(void) {
    (void)run;
    for (int i=0;i<50;i++) one();
    reset(0);
    if (!fails) puts("50 trials: 200 different-port copies silent, 100 payloads delivered, reused-port replies 50 replay + 50 unseen, 0 copy sessions");
    return fails!=0;
}
