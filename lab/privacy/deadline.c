// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E027. Can a sender infer the D008 turnaround from existing replies?
#include "timed.h"

static const uint64_t ms = S / 1000;
enum scenario { RESUME, DUPLEX, SEND_ONLY, HEALTHY, PAUSE, LOST_ACK, SLOWER, FASTER };
static const char *label[] = {"idle","duplex","one-way","healthy","pause","lost-ack","rtt-up","rtt-down"};
typedef struct {
    uint64_t sample, last, gap, probe, next, checked;
    int checks, attempts, retry;
} monitor;

static void challenge(monitor *m, axis_dpeer *a, axis_path *q) {
    axis_out o;
    axis_randombytes((uint8_t *)&q->probe_id,8);
    frame_out(a->cur,&q->ep,FR_PROBE,(uint8_t *)&q->probe_id,8,&o);
    emit(0,&o);
    m->probe = q->probe_ns = T;
    m->checks++;
    m->next = T + AXIS_PROBE_TIMEOUT_NEW_NS;
}

// One speculative exchange at most in this observation interval. Only
// locally observed sends, authenticated receipts and time enter this function.
static void observe(monitor *m, axis_dpeer *a, int sending, int cautious) {
    if (m->attempts || !a->cur || a->hs.stage || a->conf_pending) return;
    axis_path *q = path_find(a,&a->ep);
    if (!q) abort();
    if (a->last_rx_data_ns > m->last) {
        if (m->last) m->gap = a->last_rx_data_ns - m->last;
        m->last = a->last_rx_data_ns;
        m->probe = 0;
    }
    if (!q->probe_ns) m->probe = 0;
    if (!m->last && !m->probe && sending && T >= m->next) {
        m->retry=0;
        challenge(m,a,q);
    }
    uint64_t grace = m->sample / 2;
    if (m->gap > grace) grace = m->gap;
    int missed = m->last && m->gap && a->unanswered_ns && T - m->last >= grace;
    int timeout = m->probe && T - m->probe >= m->sample;
    if (!missed && !timeout) return;
    if (cautious && (!m->probe || (!m->last && !m->retry))) {
        if (!m->probe && m->checked && T-m->checked<AXIS_PROBE_TIMEOUT_NEW_NS) return;
        m->checked=T;
        m->retry=1;
        challenge(m,a,q);
        return;
    }
    if (cautious && !timeout) return;
    axis_out o = {0};
    axis_slot *old = a->cur;
    initiate(&N[0].d,a,T,&o);
    CHECK(o.len == AXIS_HS1_LEN && a->cur == old);
    emit(0,&o);
    m->attempts++;
}

static int trial(int test,int policy,int rtt,int phase,int *checks,int *attempts) {
    reset(2);
    head=tail=drop=dropped=unknown=resets=lose_ack=0;
    mute=policy!=0;
    delay=rtt/2;
    axis_dpeer *a=know(0,1,1);
    know(1,0,0);
    uint64_t start=T;
    send_data(0,1);
    flush(0);
    monitor m={0};
    for (int i=1;i<=4;i++) {
        T+=delay*ms;
        receive(i*delay);
        if (i==2) m.sample=T-start; // HELLO to RESP, historical only
    }
    settle();
    CHECK(a->cur && a->cur->have_token && m.sample==rtt*ms);
    T+=AXIS_KEEPALIVE_NS+S;
    int flow=test==DUPLEX || test==HEALTHY || test==PAUSE || test==SEND_ONLY;
    int reboot=test==RESUME || test==DUPLEX || test==SEND_ONLY || test==FASTER;
    int at=flow?2000+phase:0, first=-1, back=-1;
    for (int t=0;t<at+5000;t++,T+=ms) {
        if (t==at) {
            if (reboot) {
                N[0].ep=ep_of(2); // gateway mapping unseen by A
                restart_node(1,0);
            }
            if (test==SLOWER) delay++;
            if (test==FASTER) delay/=2;
            if (test==LOST_ACK && policy) lose_ack=1;
            N[1].got_data=0;
        }
        receive(t);
        if (t>=at && N[1].got_data && first<0) { first=t-at; N[0].got_data=0; }
        if (first>=0 && N[0].got_data && back<0) back=t-at;
        if (!(t%100)) {
            cap_q=1;
            tick(0,&spare);
            tick(1,&spare);
            cap_q=0;
        }
        int send=t%10==0;
        if (send) {
            send_data(0,1);
            int pause=(test==PAUSE && t>=at && t<at+200) ||
                (test==SEND_ONLY && t<at) || ((test==SLOWER || test==LOST_ACK) && t<at+500);
            if ((N[1].got_data || (flow && !reboot && t>=at)) && !pause) send_data(1,0);
        }
        if (policy && (policy!=3 || !(t%100)) && (policy!=4 || send)) observe(&m,a,send,policy==2);
        if (t<at) CHECK(!m.attempts);
        flush(t);
        if (back>=0 && t>at+back+3*rtt+200) break;
    }
    CHECK(first>=0 && back>=first && N[1].got_data>2 && N[0].got_data>2);
    if (mute) CHECK(!resets);
    *checks=m.checks;
    *attempts=m.attempts;
    return first;
}
int main(void) {
    puts("Policies in order: D008, fast, checked, tick100, on-send. Times in ms.");
    for (int r=10;r<=100;r*=10) for (int s=RESUME;s<=FASTER;s++) {
        int n=(s==DUPLEX || s==SEND_ONLY)?1000:1;
        int lo[5]={5000,5000,5000,5000,5000}, hi[5]={0}, met[5]={0}, probes[5]={0}, starts[5]={0};
        for (int i=0;i<n;i++) {
            int base=0;
            for (int p=0;p<5;p++) {
                int checks, attempts;
                int v=trial(s,p,r,i,&checks,&attempts);
                if (!p) base=v;
                if (v<=base) met[p]++;
                if (v<lo[p]) lo[p]=v;
                if (v>hi[p]) hi[p]=v;
                if (checks>probes[p]) probes[p]=checks;
                starts[p]+=attempts;
            }
        }
        printf("rtt=%d %-9s n=%d",r,label[s],n);
        for (int p=0;p<5;p++) printf(" %d..%d met=%d maxchecks=%d starts=%d",lo[p],hi[p],met[p],probes[p],starts[p]);
        puts("");
    }
    reset(0);
    return fails!=0;
}
