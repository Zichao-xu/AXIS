// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E035 guest only. One static device per process, two service hooks.
// The guest module and KIF remain unmodified. No live configuration edits.
#define KERNEL_LAB
#include "scale.c"
static entry senders[16];
static expanded send_keys[16];
static int kind35=-1,last_peer=-1;
static void init35(axis_device *d) {
    if (kind35>=0) return;
    const char *opt=getenv("LAB_GATE");
    if (!opt || *opt<'A' || *opt>'C' || d->npeers>16) abort();
    kind35=*opt-'A';
    int n=d->npeers;
    for (int i=0;i<n;i++) {
        axis_peer *p=&d->peers[i].hs;
        derive(senders+i,p->psk,d->id.pub,p->pub,1);
        derive(peers+i,p->psk,p->pub,d->id.pub,1);
        expand(send_keys+i,senders+i);
        expand(aes+i,peers+i);
        sorted[i]=peers[i];
    }
    qsort(sorted,n,sizeof(entry),cmp);
    for (int i=0;i<n;i++) {
        entry *e=bsearch(peers+i,sorted,n,sizeof(entry),cmp);
        if (!e) abort();
        map_index[e-sorted]=i;
    }
}
void lab35_wipe(void) {
    axis_wipe(senders,sizeof senders);
    axis_wipe(send_keys,sizeof send_keys);
    axis_wipe(peers,sizeof peers);
    axis_wipe(sorted,sizeof sorted);
    axis_wipe(aes,sizeof aes);
}
void lab35_tx(axis_device *d,axis_dpeer *who,uint8_t *bytes,uint32_t *len) {
    if (!*len || !position(bytes[0])) return;
    init35(d);
    int i=who?(int)(who-d->peers):last_peer;
    if (i<0 || i>=(int)d->npeers || *len>AXIS_HS_MAX_LEN) abort();
    pkt p={.len=*len};
    memcpy(p.m,bytes,*len);
    int request=bytes[0]==AXIS_MSG_HELLO || bytes[0]==AXIS_MSG_CONF;
    envelope(&p,senders+i,send_keys+i,request?kind35:SCAN);
    memcpy(bytes,p.m,p.len);
    *len=p.len;
}
void lab35_rx(axis_device *d,uint64_t now,const uint8_t *bytes,uint32_t len,
              const axis_endpoint *from,axis_out *out,int *rc) {
    init35(d);
    if (!len || len>1232) return;
    if (bytes[0]==AXIS_MSG_RESET) {
        axis_device_control(d,now,0,bytes,len,from,out,rc);
        return;
    }
    pkt p={.len=len};
    memcpy(p.m,bytes,len);
    uint64_t start=now35();
    int request=bytes[0]==AXIS_MSG_HELLO || bytes[0]==AXIS_MSG_CONF;
    if (request) {
        last_peer=open_gate(d,&p,d->npeers,kind35);
        if (last_peer<0) return;
    } else {
        if (bytes[0]!=AXIS_MSG_RESP || len!=AXIS_HS2_LEN) return;
        axis_index_entry *pending=ix_find(d,le32(bytes+8));
        if (!pending || pending->kind!=IX_PENDING) return;
        int i=(axis_dpeer *)pending->ptr-d->peers;
        policy=SCAN;
        if (!admit(&p,peers+i,1)) return;
        mac16(p.m+AXIS_HS2_MAC1,d->peers[i].hs.mac1_key,32,p.m,AXIS_HS2_MAC1);
    }
    uint64_t gated=now35();
    axis_device_control(d,now,0,p.m,p.len,from,out,rc);
    fprintf(stderr,"gate=%c peers=%zu type=%u bytes=%u gate_ns=%llu core_ns=%llu rc=%d\n",
            'A'+kind35,d->npeers,bytes[0],len,(unsigned long long)(gated-start),
            (unsigned long long)(now35()-gated),*rc);
}
