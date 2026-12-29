// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E050. Recompute E047 admission, cookie and receipt with OpenSSL. Generated pairs only, no secret output.
#include "axis/device.h"
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
typedef unsigned char byte;
extern int (*axis_test_rng)(byte *, size_t);
static int fail_at, draws;
static int draw(byte *p,size_t n) {
    if (++draws==fail_at) { memset(p,0x55,n/2); return -1; }
    return RAND_bytes(p,(int)n)==1?0:-1;
}
static void mac(byte out[32],const byte k[32],const void *x,size_t m,const void *y,size_t n) {
    byte in[1500];
    size_t len=0;
    assert(m+n<=sizeof in);
    memcpy(in,x,m);
    if(n) memcpy(in+m,y,n);
    assert(EVP_Q_mac(NULL,"HMAC",NULL,"SHA3-256",NULL,k,32,in,m+n,out,32,&len) && len==32);
    OPENSSL_cleanse(in,sizeof in);
}
static void open_box(byte *dst,const byte *k,const byte *seq,const byte *ad,int alen,const byte *box,int size) {
    byte iv[12]={0};
    memcpy(iv+4,seq,8);
    EVP_CIPHER_CTX *ctx=EVP_CIPHER_CTX_new();
    int z;
    assert(ctx && EVP_DecryptInit_ex(ctx,EVP_aes_256_gcm(),NULL,k,iv));
    assert(EVP_DecryptUpdate(ctx,NULL,&z,ad,alen));
    assert(EVP_DecryptUpdate(ctx,dst,&z,box,size) && z==size);
    assert(EVP_CIPHER_CTX_ctrl(ctx,EVP_CTRL_GCM_SET_TAG,16,(void *)(box+size)));
    assert(EVP_DecryptFinal_ex(ctx,dst+size,&z)==1 && !z);
    EVP_CIPHER_CTX_free(ctx);
}
static void label(byte *o,const byte *k,const char *s,const byte *p,size_t n) {
    mac(o,k,s,strlen(s),p,n);
}
static void proof(const byte *key,const byte *m,int off,int tail) {
    byte out[32];
    mac(out,key,m,off,m+off+16,tail);
    assert(!memcmp(out,m+off,16));
}
static axis_endpoint a={4,{1}},b={4,{2}};
static axis_device x,y;
static void exercise(uint64_t number,int fault) {
    byte s[96],ids[64],tx[32],rx[32],cookie[32],k[32],plain[64],prk[32],enc[32],num[32],mask[32];
    assert(RAND_bytes(s,sizeof s)==1);
    assert(!axis_device_init(&x,s,1) && !axis_device_init(&y,s+32,1));
    axis_dpeer *p=axis_device_add_peer(&x,y.id.pub,s+64,&b);
    assert(p && axis_device_add_peer(&y,x.id.pub,s+64,NULL));
    memcpy(ids,x.id.pub,32); memcpy(ids+32,y.id.pub,32);
    label(tx,s+64,"AXIS E047 admission",ids,64);
    memcpy(ids,y.id.pub,32); memcpy(ids+32,x.id.pub,32);
    label(rx,s+64,"AXIS E047 admission",ids,64);
    assert(!memcmp(tx,p->egress,32) && !memcmp(rx,p->ingress,32));
    axis_out h,c,r,f,ack;
    int rc;
    draws=0; fail_at=fault;
    y.biscuits.next_no=number;
    assert(!axis_device_tx(&x,p,1,&h));
    if (!h.len) goto stopped;
    proof(tx,h.msg,1192,16);
    label(k,tx,"AXIS E047 filter",NULL,0);
    EVP_CIPHER_CTX *aes=EVP_CIPHER_CTX_new();
    int bytes;
    assert(aes && EVP_EncryptInit_ex(aes,EVP_aes_256_ecb(),NULL,k,NULL));
    assert(EVP_EncryptUpdate(aes,plain,&bytes,h.msg+1192,16) && bytes==16 && !memcmp(plain,h.msg+1224,8));
    EVP_CIPHER_CTX_free(aes);
    axis_device_control(&y,1,1,h.msg,h.len,&a,&c,&rc);
    if (!c.len) goto stopped;
    assert(c.len==88 && rc==AXIS_HS_ECOOKIE);
    proof(rx,c.msg,72,0);
    label(k,rx,"AXIS E047 cookie",c.msg+8,32);
    mac(cookie,y.cookie_secret,a.b,a.len,h.msg+4,4);
    open_box(plain,k,(byte[8]){0},p->sent_mac1,16,c.msg+40,16);
    assert(!memcmp(plain,cookie,16));
    axis_device_control(&x,1,0,c.msg,c.len,&b,&h,&rc);
    assert(!rc && h.len==1232);
    proof(tx,h.msg,1192,16);
    axis_device_control(&y,1,1,h.msg,h.len,&a,&r,&rc);
    if (!r.len) goto stopped;
    assert(!rc && r.len==1196);
    proof(rx,r.msg,1164,16);
    label(prk,y.biscuits.key[0],"AXIS E047 receipt",NULL,0);
    mac(enc,prk,"\1",1,NULL,0);
    mac(num,prk,enc,32,"\2",1);
    mac(mask,num,r.msg+1108,56,NULL,0);
    for(int i=0;i<8;i++) {
        mask[i]^=r.msg[1100+i];
        assert(mask[i]==(byte)(number>>(8*i)));
    }
    open_box(plain,enc,mask,r.msg+4,8,r.msg+1108,40);
    assert(!memcmp(plain+32,(byte[8]){0},8));
    axis_device_control(&x,1,0,r.msg,r.len,&b,&f,&rc);
    assert(!rc && f.len==140 && !memcmp(r.msg+1100,f.msg+12,64));
    proof(tx,f.msg,108,16);
    axis_device_control(&y,1,1,f.msg,f.len,&a,&ack,&rc);
    assert(!fault && !rc && ack.len==32 && y.peers[0].cur->accepted_no==number);
    goto done;
stopped:
    assert(!p->cur && !y.peers[0].cur);
    assert((fault && draws==fault) || (number>=AXIS_REJECT_AFTER_MESSAGES && rc==AXIS_HS_ESTATE));
done:
    axis_device_free(&x); axis_device_free(&y);
    OPENSSL_cleanse(s,sizeof s);
    OPENSSL_cleanse(plain,sizeof plain);
}
int main(void) {
    axis_test_rng=draw;
    for(int i=0;i<128;i++) exercise(i==127?AXIS_REJECT_AFTER_MESSAGES-1:(uint64_t)i,0);
    int total=draws;
    assert(total>=8);
    for(int i=1;i<=total;i++) exercise(0,i);
    exercise(UINT64_MAX,0);
    exercise(AXIS_REJECT_AFTER_MESSAGES,0);
    axis_biscuits table={0};
    fail_at=0;
    assert(!axis_biscuits_rotate(&table,1));
    fail_at=draws+1;
    assert(axis_biscuits_rotate(&table,1+AXIS_BISCUIT_KEY_LIFE_NS));
    assert(!table.key_ns && !memcmp(table.key,(byte[64]){0},64));
    assert(!axis_biscuits_rotate(&table,2+AXIS_BISCUIT_KEY_LIFE_NS));
    const uint64_t life=AXIS_BISCUIT_KEY_LIFE_NS, start=table.key_ns;
    byte first[32];
    memcpy(first,table.key[0],32);
    assert(!axis_biscuits_rotate(&table,start+life+life/2));
    assert(!memcmp(first,table.key[1],32));
    assert(!axis_biscuits_rotate(&table,start+2*life));
    assert(memcmp(first,table.key[1],32) && memcmp(first,table.key[0],32));
    axis_wipe(first,sizeof first);
    axis_wipe(&table,sizeof table);
    printf("openssl_exchanges=128 failed_draws=%d rotation_failure=pass delayed_rotation=pass exhaustion=pass\n",total);
}
