// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E026. The transport never receives a mapping-change or reboot notification.
#include "timed.h"

static const uint64_t ms = S / 1000;
enum policy { D008, QUIET, FAST, GUARDED, REARM, LIMITED };
enum trial { LIVE, IDLE, STREAM, ONE_WAY, COLD, LOAD, LOST, JITTER, CLEAN, QUIESCENT, BOTH, TX_ONLY, LAST };
static const char *names[] = {"live","idle-reboot","flow-reboot","oneway-reboot","cold-reboot",
    "load-reboot","ack-loss","jitter","healthy-flow","no-demand","both-moved","healthy-tx"};

typedef struct {
    uint64_t sent, last, next, wait;
    unsigned checks, rekeys, attempts;
    axis_slot *slot;
} monitor;

// One bounded check episode at demand after idle, or when traffic goes
// unanswered. No check on a timer alone. Keep any old key until confirmation.
static void check_link(monitor *m, axis_dpeer *p, int policy, int demand) {
    if (!p->cur || p->hs.stage || p->conf_pending || p->cur != m->slot) return;
    axis_path *q = path_find(p, &p->ep);
    if (!q) abort();
    uint64_t rtt = q->srtt_ns;
    uint64_t window = rtt ? 3*rtt : AXIS_PROBE_TIMEOUT_NEW_NS;
    if (window < AXIS_PROBE_TIMEOUT_MIN_NS) window = AXIS_PROBE_TIMEOUT_MIN_NS;
    int idle = T - m->last >= AXIS_KEEPALIVE_NS;
    if (demand) m->last = T;
    // An authenticated business reply can end the earlier demand episode.
    // Probe ACKs alone must not continually rearm checks on a one-way flow.
    if (policy == REARM && m->next && p->last_rx_data_ns > m->next - AXIS_KEEPALIVE_NS)
        m->next = 0;
    if (m->sent) {
        if (!q->probe_ns || !p->unanswered_ns || p->last_rx_data_ns >= m->sent) {
            m->sent = 0;
            return;
        }
        if (T - m->sent < m->wait) return;
        if (policy == FAST || m->attempts == 2) {
            axis_out out = {0};
            initiate(&N[0].d,p,T,&out);
            CHECK(out.len == AXIS_HS1_LEN);
            emit(0,&out);
            m->rekeys++;
            m->sent = 0;
            return;
        }
        // One retry with a new id after an unanswered first check.
    } else {
        if (!demand || T < m->next || !p->unanswered_ns) return;
        if (!idle && T - p->unanswered_ns < window) return;
        m->attempts = 0;
        m->next = T + (policy == LIMITED ? AXIS_PROBE_TIMEOUT_NEW_NS : AXIS_KEEPALIVE_NS);
    }
    axis_out out;
    axis_randombytes((uint8_t *)&q->probe_id, 8);
    frame_out(p->cur,&q->ep,FR_PROBE,(uint8_t *)&q->probe_id,8,&out);
    CHECK(out.len == AXIS_OVERHEAD + 10);
    q->probe_ns = m->sent = T;
    m->wait = (policy == FAST || (policy >= REARM && m->attempts == 1)) && rtt ? rtt : window;
    if (policy >= REARM && !rtt && !m->attempts) m->wait = AXIS_PROBE_TIMEOUT_MIN_NS;
    m->attempts++;
    m->checks++;
    emit(0,&out);
}

static int trial(int test, int policy, int rtt, int offset, int print) {
    reset(2);
    head = tail = unknown = resets = drop = dropped = lose_ack = 0;
    mute = policy != D008;
    delay = rtt/2 + (test == JITTER);
    axis_dpeer *a = know(0,1,1);
    know(1,0,0);
    send_data(0,1);
    deliver();
    settle();
    CHECK(a->cur && a->cur->have_token);
    axis_path *q = path_find(a,&a->ep);
    if (!q) abort();
    // Controlled historical sample. Single-path v3 may have none.
    if (test != COLD) q->srtt_ns = rtt*ms;
    monitor m = {.last=T, .slot=a->cur};
    T += AXIS_KEEPALIVE_NS + S;
    int active = test == STREAM || test == ONE_WAY || test == CLEAN;
    int pre = active ? 2000 + offset : 0;
    int first = -1, reply = -1;
    int live = test == LIVE || test == LOST || test == JITTER || test == CLEAN || test == QUIESCENT || test == TX_ONLY;
    int end = test == CLEAN || test == QUIESCENT || test == TX_ONLY ? 59999 : 22000;
    uint64_t fwd = 0, back = 0;
    for (int t = -pre; t <= end; t++, T += ms) {
        if (!t) {
            fwd = N[1].got_data;
            back = N[0].got_data;
            if (test != CLEAN && test != JITTER && test != LOST && test != TX_ONLY) N[0].ep = ep_of(2);
            if (test == BOTH) N[1].ep = ep_of(3);
            if (!live) restart_node(1,0);
            if (test == LOAD) N[1].under_load = 1;
            if (test == LOST && policy >= FAST) lose_ack = 1;
        }
        receive(t);
        if (t >= 0 && N[1].got_data > fwd && first < 0) first = t;
        if (first == t) back = N[0].got_data;
        if (first >= 0 && N[0].got_data > back && reply < 0) reply = t;
        if (t % 100 == 0) {
            cap_q = 1;
            tick(0,&spare);
            tick(1,&spare);
            cap_q = 0;
        }
        int demand = t % 10 == 0 && test != QUIESCENT;
        if (demand) {
            send_data(0,1);
            // ACK-loss and jitter controls are application-silent until the
            // check deadline. Other exchanges return data as soon as possible.
            if ((t < 0 && test != ONE_WAY && N[1].got_data) ||
                (first >= 0 && test != TX_ONLY && ((test != LOST && test != JITTER) || t >= 2500))) send_data(1,0);
        }
        if (policy >= FAST) check_link(&m,a,policy,demand);
        flush(t);
        if (test != CLEAN && reply >= 0 && t >= reply + 2*rtt + 100) break;
    }
    if (mute) CHECK(resets == 0);
    if (test == QUIESCENT || test == BOTH) CHECK(first == -1 && reply == -1);
    else if (test == TX_ONLY) CHECK(first >= 0 && reply == -1 && N[1].got_data > 5900);
    else CHECK(first >= 0 && reply >= first && N[0].got_data > back+1 && N[1].got_data > fwd+1);
    if (test == QUIESCENT) CHECK(!m.checks && !m.rekeys);
    if (test == CLEAN) CHECK(m.checks <= 1 && !m.rekeys);
    if (test == LOST && policy >= FAST) CHECK(!lose_ack);
    if (live && policy >= GUARDED) CHECK(!m.rekeys);
    if (print) printf(" %d/%d:%u:%u",first,reply,m.checks,m.rekeys);
    return first;
}
// Count existing D008 traffic separately. Sends toward the obsolete port
// disappear before reaching the timed queue, so count at the emit boundary.
static int old_sends, live_sends, late_sends;
static uint64_t started;
static void traffic(void *ctx, const axis_out *o) {
    int sender = (int)(intptr_t)ctx;
    if (sender==1 && o->len==AXIS_OVERHEAD+10) {
        if (eq(&o->to,&N[0].ep)) live_sends++;
        else old_sends++;
        if (T-started>=50*S) late_sends++;
    }
    emit(sender,o);
}
static void followup(int cfg, int defer, int reverted) {
    reset(2);
    head=tail=drop=lose_ack=0;
    delay=50;
    mute=1;
    know(0,1,1);
    axis_dpeer *b=know(1,0,cfg);
    axis_endpoint prior=N[0].ep;
    if (cfg) CHECK(axis_device_add_path(&N[1].d,b,&prior)==0);
    send_data(0,1);
    deliver();
    settle();
    CHECK(path_find(b,&prior) && path_find(b,&prior)->cfg==cfg);
    N[0].ep=ep_of(2);
    // One empty packet on lane zero after remapping. No further demand.
    axis_out out;
    axis_dpeer *a=peer_of(0,1);
    confirm(a->cur,&a->ep,&out);
    emit(0,&out);
    flush(0);
    old_sends=live_sends=late_sends=0;
    started=T;
    int first=-1,back=-1,old=0,current=0,late=0;
    for (int t=0;t<=82000;t++,T+=ms) {
        if (t==60000) {
            old=old_sends; current=live_sends; late=late_sends;
            CHECK(eq(&b->ep,&N[0].ep)==!reverted);
            if (!defer) CHECK((path_find(b,&prior)!=NULL)==cfg);
            CHECK((late_sends!=0)==(cfg && !defer && !reverted));
            if (reverted && !defer) {
                axis_path *alt=path_best(b,NULL);
                CHECK(!path_find(b,&b->ep) && alt && alt->srtt_ns && eq(&alt->ep,&prior));
                axis_endpoint pri,sec;
                CHECK(axis_device_paths(&N[1].d,b,0,&pri,&sec)==1 && eq(&pri,&prior));
                CHECK(axis_device_paths(&N[1].d,b,1,&pri,&sec)==1 && eq(&pri,&prior));
            }
            CHECK(!N[0].got_data && !N[1].got_data);
        }
        if (t==30000 && reverted) N[0].ep=prior;
        receive(t);
        if (t%100==0) {
            // Hold new probe scheduling only. Keep device maintenance,
            // in-flight expiry, key erasure and other timers running.
            if (defer && T-started>=AXIS_KEEPALIVE_NS && t<60000)
                for (int i=0;i<AXIS_PATHS;i++)
                    if (b->path[i].state && b->path[i].next_ns<=T)
                        b->path[i].next_ns=T+100*ms;
            for (int i=0;i<2;i++) axis_device_tick(&N[i].d,T,traffic,(void *)(intptr_t)i);
        }
        if (t>=60000 && !(t%10)) {
            send_data(1,0);
            if (N[0].got_data) send_data(0,1);
        }
        flush(t);
        if (N[0].got_data && first<0) first=t-60000;
        if (N[1].got_data && back<0) back=t-60000;
        if (back>=0 && N[1].got_data>2) break;
    }
    CHECK(first>=0 && back>=first);
    if (reverted && !defer) CHECK(first==50 && back==100);
    printf("D008 60s cfg=%d defer=%d revert=%d old=%d current=%d last10s=%d resume=%d/%d\n",
           cfg,defer,reverted,old,current,late,first,back);
}
int main(void) {
    for (int rtt=10;rtt<=100;rtt*=10) for (int s=0;s<LAST;s++) {
        printf("%3d %-14s", rtt, names[s]);
        int v[6];
        for (int p=D008;p<=LIMITED;p++) v[p]=trial(s,p,rtt,0,1);
        if (s==IDLE || s==LOAD) CHECK(v[D008]==v[FAST]);
        if (s==LIVE) CHECK(v[D008]==v[QUIET] && v[D008]==rtt/2);
        puts("");
    }
    for (int s=STREAM;s<=ONE_WAY;s++) {
        int lo=22000, hi=0;
        for (int phase=0;phase<1000;phase+=10) {
            int elapsed=trial(s,LIMITED,100,phase,0);
            if (elapsed<lo) lo=elapsed;
            if (elapsed>hi) hi=elapsed;
        }
        printf("100 phases %s %d..%d ms\n",names[s],lo,hi);
    }
    for (int i=0;i<=1;i++) {
        followup(0,i,0);
        followup(1,i,0);
        followup(1,i,1);
    }
    reset(0);
    return fails!=0;
}
