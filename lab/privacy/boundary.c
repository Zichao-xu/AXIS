// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E032. Two executions fork after the last common observation. No sockets.
#define PATH_CONTROLS
#include "path-proof.c"
#include <unistd.h>
#include <sys/wait.h>

enum history { HEALTHY, SILENT, NATIVE, EVENT10, EVENT11 };
typedef struct {
    int before_deadline, delivered_at_5, first, started, reset;
} result;

static result trace(enum history h) {
    result r={.first=-1,.started=-1};
    axis_dpeer *a=peer_of(0,1);
    mute=h!=NATIVE;
    if (h!=HEALTHY) {
        N[0].ep=ep_of(2);
        restart_node(1,0);
    }
    for (int t=0;t<=50;t++,T+=ms) {
        // Count input at A before processing any event at this instant.
        for (int i=head;i<tail && wire[i%256].due<=t;i++)
            if (t<=10 && wire[i%256].p.to==0) r.before_deadline++;
        receive(t);
        if (t==5) r.delivered_at_5=N[1].got_data;
        if (N[1].got_data && r.first<0) r.first=t;
        if ((h==EVENT10 && t==10) || (h==EVENT11 && t==11)) {
            if (t<=10) r.before_deadline++;
            axis_out o={0};
            initiate(&N[0].d,a,T,&o);
            CHECK(o.len==AXIS_HS1_LEN);
            emit(0,&o);
        }
        if (!(t%10)) send_data(0,1);
        if (a->hs.stage && r.started<0) r.started=t;
        flush(t);
    }
    r.reset=resets;
    return r;
}
static result branch(enum history h) {
    int pipefd[2],status=0;
    if (pipe(pipefd)) abort();
    pid_t pid=fork();
    if (pid<0) abort();
    if (!pid) {
        close(pipefd[0]);
        result r=trace(h);
        if (write(pipefd[1],&r,sizeof r)!=sizeof r) _exit(2);
        _exit(!!fails);
    }
    close(pipefd[1]);
    result r={0};
    CHECK(read(pipefd[0],&r,sizeof r)==sizeof r);
    close(pipefd[0]);
    CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));
    return r;
}

// Test every binary decision rule on the two local histories. The action
// includes all scheduling up to the cutoff, not a single timer tick.
static int feasible(int distinguishable) {
    int count=0;
    for (int rule=0;rule<4;rule++) {
        int action0=rule&1,action1=(rule>>distinguishable)&1;
        if (!action0 && action1) count++;
    }
    return count;
}
int main(void) {
    (void)run;
    reset(2);
    delay=5;
    axis_dpeer *a=know(0,1,1);
    know(1,0,0);
    send_data(0,1);
    deliver();
    settle();
    CHECK(a->cur && a->cur->have_token && !a->hs.stage && !a->conf_pending);
    T+=S;
    CHECK(!N[1].got_data && qh==qt);
    const char *names[]={"healthy","silent restart","D008 restart","event at 10","event at 11"};
    result v[5];
    for (int i=HEALTHY;i<=EVENT11;i++) {
        v[i]=branch(i);
        printf("%s | input-through-10=%d B-at-5=%d HELLO=%d first=%d RESETs=%d\n",names[i],
            v[i].before_deadline,v[i].delivered_at_5,v[i].started,v[i].first,v[i].reset);
    }
    CHECK(v[HEALTHY].delivered_at_5==1 && !v[SILENT].delivered_at_5);
    CHECK(!v[HEALTHY].before_deadline && !v[SILENT].before_deadline);
    CHECK(v[HEALTHY].started<0 && v[SILENT].started<0 && !v[SILENT].reset);
    CHECK(v[NATIVE].before_deadline && v[NATIVE].started==10 && v[NATIVE].first==35);
    CHECK(v[EVENT10].first==35 && v[EVENT11].first==45);
    CHECK(!feasible(0) && feasible(1)==1);
    printf("feasible rules: identical observations=%d independent distinguishing bit=%d\n",
           feasible(0),feasible(1));
    reset(0);
    return fails!=0;
}
