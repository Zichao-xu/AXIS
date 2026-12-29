// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E045. Exercise the stock and paired handshakes with one lost datagram.
#include "timed.h"
#include <assert.h>
static int lose_at, sent, bytes, lost_kind;
static void count_setup(pkt *m) {
    assert(m->len<=1232);
    bytes+=m->len;
    if (++sent==lose_at) drop=lost_kind=axis_msg_type(m->m,m->len);
}
static void setup(int rtt,int cookie,int lost,int early,int shift) {
    reset(2);
    delay=rtt/2;
    mute=1;
    head=tail=drop=dropped=unknown=resets=lost_kind=sent=bytes=0;
    lose_at=lost;
    wrap_control=count_setup;
    N[1].under_load=cookie;
    axis_dpeer *p=know(0,1,1);
    assert(p && know(1,0,0));
    int ready=-1,used=0,sample=0;
    for (int t=0;t<=15000;t++,T+=S/1000) {
        receive(t);
        // First observed response only, before any timeout.
        if (!sample && t>0 && t<1000 && (p->conf_pending || p->cookie_ns)) {
            sample=t;
            if (shift) {
                delay=600;
                for (int i=head;i<tail;i++) wire[i%256].due=t+delay;
            }
        }
        if (peer_of(0,1)->cur) {
            assert(peer_of(1,0)->cur);
            ready=t;
            break;
        }
        assert(!N[0].got_data && !N[1].got_data);
        if (!(t%100)) {
            int measured=sample && 3*sample<=1000;
            int eligible=early==1 || (measured && (early==2 || (early==3 && p->conf_pending)));
            if (eligible && !used && (p->hs.stage || p->conf_pending) && T-p->last_sent_ns>=S) {
                axis_out retry={0};
                if (p->conf_pending) resend(p,T,&retry);
                else {
                    cancel_pending(&N[0].d,p);
                    initiate(&N[0].d,p,T,&retry);
                }
                assert(retry.len);
                emit(0,&retry);
                used=1;
            }
            cap_q=1;
            tick(0,&spare);
            tick(1,&spare);
            cap_q=0;
        }
        if (!(t%10)) assert(!send_data(0,1));
        flush(t);
    }
    assert(ready>=0 && dropped==!!lost && !resets);
    if (!lost && !used && !shift) {
        assert(ready==(2+cookie)*rtt);
        assert(sent>=4+2*cookie);
        if (rtt<=100) assert(bytes==AXIS_HS1_LEN+AXIS_HS2_LEN+AXIS_HS3_LEN+AXIS_OVERHEAD+
                      cookie*(AXIS_COOKIE_LEN+AXIS_HS1_LEN));
    }
    wrap_control=NULL;
    assert(send_data(0,1) && send_data(1,0));
    flush(ready);
    T+=delay*(S/1000);
    receive(ready+delay);
    assert(N[0].got_data==1 && N[1].got_data==1);
    printf("%d %d %d %d %d %d %d %d %d %d %d %d\n",AXIS_PROTOCOL_VERSION,rtt,cookie,lost,lost_kind,
           ready,ready+delay,sent,bytes,early,used,shift);
}
int main(void) {
    (void)restart_node;
    puts("version rtt_ms cookie loss_position lost_type confirmed_ms delivered_ms setup_datagrams setup_bytes early used shift");
    int rtts[]={10,100,1000,1200};
    for (int r=0;r<4;r++)
        for (int c=0;c<=1;c++)
            for (int i=0;i<=(r<2?4+2*c:0);i++)
                for (int early=0;early<4;early++) setup(rtts[r],c,i,early,0);
    for (int c=0;c<=1;c++)
        for (int early=0;early<4;early++) setup(100,c,0,early,1);
    reset(0);
    return fails!=0;
}
