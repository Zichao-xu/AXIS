/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// E038, inserted into the disposable E037 fixture. One direction, static roster.
// 4 ways and one set per peer are experimental cache sizing points.
enum { WAYS38=4, M2OFF38=AXIS_HS1_MAC1+16 };
typedef struct { uint8_t v[16]; int present; } prediction;
static prediction send38[MAX],recv38[MAX];
static int sets38[MAX][WAYS38]; // peer plus one, zero means empty
static int pressure38,hit38;
static unsigned calls38;
// Provision a domain-separated prediction key. Never use a traffic or biscuit key.
static uint8_t cached38[MAX][32];
static void key38(uint8_t *key,const entry *e) {
    const char label[]="AXIS E038 next HELLO";
    axis_hmac(key,e->key,32,label,sizeof label-1,NULL,0);
}
static void derive38(prediction *p,const uint8_t *key,const uint8_t *box) {
    expanded k;
    CHECK(!aes_v8_set_encrypt_key(key,256,&k));
    aes_v8_encrypt(box+AXIS_BISCUIT_LEN-16,p->v,&k);
    axis_wipe(&k,sizeof k);
    p->present=1;
}
static void forget38(int i,int n) {
    if (!recv38[i].present) return;
    int *set=sets38[short_id(recv38[i].v)%n];
    for (int j=0;j<WAYS38;j++) if (set[j]==i+1) set[j]=0;
    axis_wipe(&recv38[i],sizeof(prediction));
}
static void refresh38(int i,int n,const uint8_t *box) {
    forget38(i,n);
    derive38(recv38+i,cached38[i],box);
    int *set=sets38[short_id(recv38[i].v)%n];
    for (int j=0;j<WAYS38;j++) if (!set[j]) { set[j]=i+1; return; }
    axis_wipe(recv38+i,sizeof(prediction)); // full set only costs a miss
}
static int route38(const pkt *h,int n) {
    hit38=0;
    if (h->len!=AXIS_HS1_LEN+8 || axis_msg_type(h->m,AXIS_HS1_LEN)!=AXIS_MSG_HELLO) return -1;
    const uint8_t *salt=h->m+M2OFF38,*mac=h->m+AXIS_HS1_MAC1;
    const int *set=sets38[short_id(salt)%n];
    int slot=-1;
    for (int j=0;j<WAYS38;j++) {
        int i=set[j]-1;
        if (i<0 || i>=n || !recv38[i].present || axis_ct_compare(salt,recv38[i].v,16)) continue;
        if (slot>=0) { slot=-1; break; }
        slot=i;
    }
    if (slot>=0 && !hub.peers[slot].removed &&
        aes_hint(aes+slot,mac)==short_id(h->m+AXIS_HS1_LEN)) {
        uint8_t full[32];
        axis_hmac(full,peers[slot].key,32,h->m,AXIS_HS1_MAC1,salt,16);
        int ok=!axis_ct_compare(full,mac,16);
        axis_wipe(full,sizeof full);
        // On failed MAC, C could only pick this same key or reject ambiguity.
        if (!ok) return -1;
        hit38=1;
        return slot;
    }
    calls38++;
    int i=select_peer(h,n,FILTER);
    return i>=0 && !hub.peers[i].removed?i:-1;
}
static void emit38(pkt *h,const expanded *sender,int i) {
    uint8_t *salt=h->m+M2OFF38;
    if (send38[i].present) {
        memcpy(salt,send38[i].v,16);
        axis_wipe(send38+i,sizeof(prediction)); // once per new attempt
    } else if (axis_randombytes(salt,16)) abort();
    envelope(h,&tx37,sender,FILTER);
    samples[i]=*h;
}
static void challenge38(pkt *h,const axis_endpoint *server,int i,int n) {
    pkt native=*h;
    native.len-=8;
    native37(&native,&hub.id);
    axis_out o;
    CHECK(!cookie_gate(&hub,T,1,native.m,AXIS_HS1_MAC1,&source37,&o));
    CHECK(o.len==AXIS_COOKIE_LEN);
    pkt k=packet37(&o);
    policy=SCAN;
    protect(&k,&back37);
    CHECK(admit(&k,&rx37,1));
    int rc;
    axis_device_control(&client37,T,0,k.m,AXIS_COOKIE_LEN,server,&o,&rc);
    CHECK(!rc && o.len==AXIS_HS1_LEN);
    *h=packet37(&o);
    expanded sender;
    expand(&sender,&tx37);
    envelope(h,&tx37,&sender,FILTER);
    axis_wipe(&sender,sizeof sender);
    CHECK(route38(h,n)==i && !hit38);
    native=*h;
    native.len-=8;
    native37(&native,&hub.id);
    CHECK(cookie_gate(&hub,T,1,native.m,AXIS_HS1_MAC1,&source37,&o));
}
