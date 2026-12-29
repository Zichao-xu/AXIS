// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E028. Sender and receiver observe only their own authenticated events.
#include "timed.h"
static const uint64_t ms = S/1000;
enum mode { BASE, DIRECT, VERIFY, QUARTER };
enum test { ONE, BOTH, COLD, PAUSE, LOSS, SHIFT, GAP, DOUBLE, BURST, QUIET, TRIPLE, DOWN, IDLE, EARLY, LOST_DATA, BOTH_SHIFT, LONG, LATE, LEGACY, BURST_RESTART };
static const char *names[]={"one","both","cold","pause","loss","shift","gap","double","burst","quiet","triple","down","idle","early","lost-data","both-shift","long","late","legacy","burst-restart"};
typedef struct {
    uint64_t empty, data, gap, start, sample, interval, sent[3], id[3], verified;
    int pending, ack, starts, checks;
} sender;
typedef struct { uint64_t last, gap, empty; int count; } receiver;
static sender a;
static receiver b;
// E044 extends the same fixture. Zero defaults preserve the E028 grid.
static int force_cookie, extra_loss, extra_check;
static void matched(const uint8_t *id) {
    for (int i=0;i<a.pending;i++)
        if (!memcmp(id,&a.id[i],8)) a.ack=1;
}
static void challenge(axis_dpeer *p) {
    axis_out o;
    int i=a.pending++;
    CHECK(i<3);
    a.sent[i]=T;
    axis_randombytes((uint8_t *)&a.id[i],8);
    frame_out(p->cur,&p->ep,FR_PROBE,(uint8_t *)&a.id[i],8,&o);
    CHECK(o.len==AXIS_OVERHEAD+10);
    emit(0,&o);
    a.checks++;
}
// Rate limit across transitions. No timer or response to an empty packet.
static void feedback(axis_dpeer *p, int received, int sent, uint64_t interval) {
    if (sent) {
        if (b.last) b.gap=T-b.last;
        b.last=T;
    }
    if (!received || sent || (b.empty && T-b.empty<interval)) return;
    if (b.last && T-b.last<b.gap) return;
    axis_out o;
    confirm(p->cur,&p->ep,&o);
    CHECK(o.len==AXIS_OVERHEAD);
    emit(1,&o);
    b.count++;
    b.empty=T;
}
static void monitor(axis_dpeer *p,int policy) {
    if (!a.start) a.start=T;
    if (a.starts || !p->cur || p->hs.stage || p->conf_pending) return;
    if (a.ack) {
        a.verified=T;
        a.pending=a.ack=0;
    }
    if (p->last_rx_data_ns>a.data) {
        if (a.data) a.gap=p->last_rx_data_ns-a.data;
        a.data=p->last_rx_data_ns;
        a.pending=0;
    }
    if (a.empty && a.empty>a.sent[0]) a.pending=0;
    uint64_t last=a.empty>a.verified?a.empty:a.verified;
    int duplex=a.data && a.data>last && a.gap;
    if (a.data>last && !a.gap) last=a.data;
    uint64_t grace=a.gap>a.sample/2?a.gap:a.sample/2;
    if (!a.pending) {
        if (duplex) {
            if (T-a.data<grace) return;
        } else if (last ? T-last<a.interval : T-a.start<a.sample) return;
        if (policy!=DIRECT || (!duplex && last)) {
            challenge(p);
            return;
        }
    } else {
        if (a.pending==1 && T-a.sent[0]>=a.sample/2) challenge(p);
        if (a.pending<2 || T-a.sent[1]<a.sample) return;
        if (extra_check && a.pending==2) challenge(p);
        if (extra_check && T-a.sent[2]<a.sample) return;
    }
    axis_out o={0};
    axis_slot *old=p->cur;
    initiate(&N[0].d,p,T,&o);
    CHECK(o.len==AXIS_HS1_LEN && old==p->cur);
    emit(0,&o);
    a.starts++;
}
static int trial(int s,int policy,int r,int phase) {
    reset(2);
    head=tail=drop=dropped=unknown=resets=lose_ack=0;
    mute=policy!=BASE;
    delay=r/2;
    axis_dpeer *p=know(0,1,1);
    know(1,0,0);
    uint64_t start=T;
    send_data(0,1);
    flush(0);
    a=(sender){.interval=policy==QUARTER?AXIS_PROBE_NS:AXIS_PROBE_TIMEOUT_NEW_NS};
    b=(receiver){0};
    observe_ack=matched;
    for (int i=1;i<=4;i++) {
        T+=delay*ms;
        receive(i*delay);
        if (i==2) a.sample=T-start;
    }
    settle();
    a.empty=0; // The initial key confirmation predates demand.
    CHECK(p->cur && p->cur->have_token && a.sample==r*ms);
    T+=AXIS_KEEPALIVE_NS+S;
    int restart=s==ONE || s==BOTH || s==COLD || s==DOWN || s==BURST_RESTART;
    int at=(s==COLD || s==DOWN || s==EARLY)?0:2000+phase;
    int first=-1,back=-1,empties=0,checks=0,lost=0;
    int end=restart?at+4000:(s==LONG || s==LEGACY)?60000:6000;
    for (int t=0;t<end;t++,T+=ms) {
        if (t==at) {
            if (restart) {
                N[0].ep=ep_of(2);
                restart_node(1,0);
                N[1].under_load=force_cookie;
                b=(receiver){.count=b.count};
            }
            if (s==LATE || s==EARLY || s==SHIFT || s==BOTH_SHIFT) delay++;
            if (s==LOST_DATA) lost=1;
            if (s==DOWN) delay/=2;
            if (s==LATE || s==LOSS || s==DOUBLE || s==TRIPLE) empties=1;
            if (s==DOUBLE) checks=1;
            if (s==TRIPLE) checks=2;
            if (s==TRIPLE) checks+=extra_loss;
        }
        uint64_t prev=N[1].got_data;
        receive(t);
        int received=N[1].got_data>prev;
        if (t>=at && restart && received && first<0) { first=t-at; N[0].got_data=0; }
        if (first>=0 && N[0].got_data && back<0) back=t-at;
        if (!(t%100)) {
            cap_q=1;
            tick(0,&spare);
            tick(1,&spare);
            cap_q=0;
        }
        int send=s!=IDLE && t%10==0;
        if ((s==BURST || s==BURST_RESTART) && t%370>=130) send=0;
        int reverse=s==BOTH || s==PAUSE || s==GAP || s==LOST_DATA || s==BOTH_SHIFT;
        if (s==PAUSE && t>=at && t<at+200) reverse=0;
        if (s==GAP && t==at) reverse=0;
        if (restart && t>=at) reverse=first>=0;
        int sent=reverse && !(t%10) && N[1].got_data && send_data(1,0);
        if (send) send_data(0,1);
        if (policy) {
            if (send) monitor(p,policy);
            if (s!=LEGACY) feedback(peer_of(1,0),received,sent,a.interval);
        }
        if (t<at && restart) CHECK(!a.starts);
        flush(t);
        // Simulate loss only on traffic actually sent, before delivery.
        for (int j=tail-1;j>=head && wire[j%256].due==t+delay;j--) {
            pkt *x=&wire[j%256].p;
            if (x->to || axis_msg_type(x->m,x->len)!=AXIS_MSG_DATA) continue;
            int *n=x->len==AXIS_OVERHEAD?&empties:x->len==AXIS_OVERHEAD+10?&checks:x->len==AXIS_OVERHEAD+4?&lost:NULL;
            if (n && *n) {
                (*n)--;
                for (int k=j;k<tail-1;k++) wire[k%256]=wire[(k+1)%256];
                tail--;
            }
        }
        if (restart && back>=0 && t>at+back+3*r+400) break;
    }
    if (restart) CHECK((mute ? a.starts==1 : resets>0) && first>=0 && back>=first && N[1].got_data>2 && N[0].got_data>2);
    else if (s!=IDLE) CHECK(N[1].got_data>100);
    if (mute) {
        CHECK(!resets && !lost && !empties && !checks);
        if (s==IDLE) CHECK(!a.starts && !b.count && !a.checks);
        if (s==LONG) CHECK(!a.starts && !a.checks && b.count==(policy==QUARTER?240:60));
        if (s==TRIPLE) CHECK(a.starts==(!extra_check || extra_loss));
        if (!restart && s!=TRIPLE && policy!=DIRECT) CHECK(!a.starts);
    }
    return first;
}
static void empty_rx(void) { a.empty=T; }
#ifndef AXIS_GRID_EMBEDDED
int main(void) {
    observe_empty=empty_rx;
    puts("rtt case phases | D008 direct1s verify1s verify250ms (ms,met,starts,checks,empty)");
    for (int r=10;r<=100;r*=10) for (int s=ONE;s<=BURST_RESTART;s++) {
        int n=s==ONE || s==BOTH?1000:s==BURST_RESTART?370:1;
        int lo[4]={5000,5000,5000,5000},hi[4]={-1,-1,-1,-1},met[4]={0},starts[4]={0},checks[4]={0},empty[4]={0};
        for (int i=0;i<n;i++) {
            int base=0;
            for (int p=0;p<4;p++) {
                int v=trial(s,p,r,i);
                if (!p) base=v;
                if (v>=0 && v<=base) met[p]++;
                if (v<lo[p]) lo[p]=v;
                if (v>hi[p]) hi[p]=v;
                starts[p]+=a.starts;
                if (a.checks>checks[p]) checks[p]=a.checks;
                if (b.count>empty[p]) empty[p]=b.count;
            }
        }
        printf("%d %s %d",r,names[s],n);
        for (int p=0;p<4;p++) printf(" | %d..%d %d %d %d %d",lo[p],hi[p],met[p],starts[p],checks[p],empty[p]);
        puts("");
    }
    reset(0);
    return fails!=0;
}
#endif
