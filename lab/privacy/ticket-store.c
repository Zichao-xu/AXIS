// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E030. Single-writer process-exit tests. No claim of power-loss atomicity.
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#define TICKET_TEST
#include "ticket.c"

static char path[]="/tmp/axis-ticket-XXXXXX";
static uint64_t load_state(void) {
    int fd=open(path,O_RDONLY);
    if (fd<0) return 0;
    uint8_t buf[9];
    ssize_t n=read(fd,buf,sizeof buf);
    close(fd);
    uint64_t value=0;
    if (n==8) memcpy(&value,buf,8);
    return value;
}
static void store_state(uint64_t value) {
    int fd=open(path,O_WRONLY);
    if (fd<0 || pwrite(fd,&value,8,0)!=8 || fsync(fd) || close(fd)) abort();
}
enum step { BEFORE, AFTER, SENT, UNSAFE };
static void stop_at(const pkt *p,int policy,int step) {
    int f[2],status=0;
    if (pipe(f)) abort();
    pid_t child=fork();
    if (!child) {
        close(f[0]);
        uint64_t next=propose(p,load_state(),policy,0);
        if (!next) _exit(2);
        if (step==BEFORE) _exit(0);
        if (step!=UNSAFE) store_state(next);
        if (step==AFTER) _exit(0);
        axis_out o;
        axis_device_unknown(&N[1].d,le32(p->m+4),&p->from,T,&o);
        if (o.len!=AXIS_RESET_LEN || write(f[1],o.msg,o.len)!=(ssize_t)o.len) _exit(3);
        _exit(0);
    }
    if (child<0) abort();
    close(f[1]);
    uint8_t reply[AXIS_RESET_LEN];
    ssize_t n=read(f[0],reply,sizeof reply);
    close(f[0]);
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
    CHECK(n==((step==SENT || step==UNSAFE)?AXIS_RESET_LEN:0));
    restart_node(1,0);
    int usable=propose(p,load_state(),policy,0)!=0;
    CHECK(usable==(step==BEFORE || step==UNSAFE));
    printf("policy=%d exit=%d reply=%zd redeem-after-reload=%d\n",policy,step,n,usable);
}
static pkt issued(void) {
    CHECK(send_data(0,1));
    pkt p=Q[qh++%256];
    attach(&p);
    return p;
}
int main(void) {
    (void)trial;
    (void)unwrap;
    int fd=mkstemp(path);
    if (fd<0) return 1;
    close(fd);
    reset(2);
    know(0,1,1);
    know(1,0,0);
    send_data(0,1);
    settle();
    trusted=N[0].ep;
    pkt recorded=issued(), legitimate=issued(), next=issued();
    legitimate.from=next.from=ep_of(2);
    pkt copy=legitimate;
    copy.from=ep_of(3);
    restart_node(1,0);
    for (int policy=SINGLE;policy<=SERIAL;policy+=2) {
        uint64_t initial=propose(&recorded,grant,policy,1);
        CHECK(initial);
        CHECK(!!propose(&recorded,initial,policy,0)==(policy==SINGLE));
        for (int step=BEFORE;step<=UNSAFE;step++) {
            store_state(initial);
            stop_at(&legitimate,policy,step);
        }
        uint64_t used=propose(&copy,initial,policy,0);
        CHECK(used && !propose(&legitimate,used,policy,0));
        CHECK(!!propose(&next,used,policy,0)==(policy==SERIAL));
        CHECK(!propose(&legitimate,grant*2,policy,0));
        CHECK(!propose(&legitimate,0,policy,0));
        for (size_t bit=0;bit<legitimate.len*8;bit++) {
            pkt bad=legitimate;
            bad.m[bit/8]^=1u<<(bit%8);
            CHECK(!propose(&bad,initial,policy,0));
        }
        store_state(used);
        CHECK(!propose(&legitimate,load_state(),policy,0));
        store_state(initial);
        CHECK(propose(&legitimate,load_state(),policy,0));
        CHECK(!truncate(path,4));
        CHECK(!propose(&legitimate,load_state(),policy,0));
        printf("policy=%d tamper=%zu recorded-redeems=%d first-copy=accept original=drop next=%d rollback=accept truncated=drop\n",
               policy,legitimate.len*8,policy==SINGLE,policy==SERIAL);
    }
    CHECK(!propose(&copy,grant,PIN,0) && !propose(&legitimate,grant,PIN,0));
    uint64_t limit=reserve(propose(&recorded,grant,BLOCK,1));
    CHECK(limit>grant && !propose(&next,limit,BLOCK,0));
    CHECK(reserve(grant+UINT32_MAX-1)==grant+UINT32_MAX);
    CHECK(!propose(&next,grant+UINT32_MAX,SERIAL,0));
    puts("block-tail=drop counter-exhaustion=closed");
    trusted=legitimate.from;
    CHECK(!propose(&copy,grant,PIN,0) && propose(&legitimate,grant,PIN,0));
    copy.from=trusted;
    CHECK(propose(&copy,grant,PIN,0));
    puts("stale-pin=both-drop current-pin=other-drop same-source-copy=accept");
    CHECK(!unlink(path));
    reset(0);
    return fails!=0;
}
