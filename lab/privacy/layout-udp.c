// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E048. Canonical optional-field comparison on self-owned loopback sockets only.
#include "src/device.c"
static int confirm_busy;
#define hint minimal_hint
#define main minimal_suite
#include "minimal.c"
#undef main
#undef hint
#include <assert.h>

enum { VARIABLE=AXIS_PROTOCOL_VERSION==249, COMPACT=AXIS_PROTOCOL_VERSION>=248, TOTAL=AXIS_HS1_LEN,
       COOKIE_AT=AXIS_HS1_MAC1+16, SHORT=TOTAL-16, N=64 };
static int same16(const uint8_t *v) { return !memcmp(v,(uint8_t[16]){0},16); }
static int widths[9],bits;
static unsigned width_for(uint32_t x) {
    return x<64?1:x<16384?2:x<(1u<<30)?4:8;
}
// RFC 9000 section 16, restricted here to minimal encodings of uint32_t.
static void integer(uint8_t *dst,uint32_t x,unsigned w) {
    for (unsigned j=w;j;j--) { dst[j-1]=(uint8_t)x; x>>=8; }
    dst[0]|=w==1?0:w==2?64:w==4?128:192;
}

// In the optional layout a present authenticator precedes the KEM key.
// An absent authenticator has one canonical inner representation.
static size_t encode_hello(uint8_t *dst,const uint8_t *src) {
    if (!COMPACT) { memcpy(dst,src,TOTAL); return TOTAL; }
    size_t width=same16(src+COOKIE_AT)?0:16;
    if (VARIABLE && !width) {
        uint32_t index=le32(src+4);
        unsigned w=width_for(index);
        memcpy(dst,src,4);
        integer(dst+4,index,w);
        memcpy(dst+4+w,src+8,COOKIE_AT-8);
        memcpy(dst+COOKIE_AT-4+w,src+COOKIE_AT+16,TOTAL-COOKIE_AT-16);
        return SHORT-4+w;
    }
    memcpy(dst,src,8);
    if (width) memcpy(dst+8,src+COOKIE_AT,16);
    memcpy(dst+8+width,src+8,COOKIE_AT-8);
    memcpy(dst+COOKIE_AT+width,src+COOKIE_AT+16,TOTAL-COOKIE_AT-16);
    return SHORT+width;
}
static int decode_hello(uint8_t *dst,const uint8_t *src,size_t size) {
    if (VARIABLE && size!=TOTAL) {
        if (size<SHORT-3 || size>SHORT+4) return 0;
        unsigned w=1u<<(src[4]>>6);
        if (size!=SHORT-4+w) return 0;
        uint64_t x=src[4]&63;
        for (unsigned j=1;j<w;j++) x=(x<<8)|src[4+j];
        if (x>UINT32_MAX || width_for((uint32_t)x)!=w) return 0;
        memcpy(dst,src,4);
        for (unsigned j=0;j<4;j++) dst[4+j]=(uint8_t)(x>>(8*j));
        memcpy(dst+8,src+4+w,COOKIE_AT-8);
        memset(dst+COOKIE_AT,0,16);
        memcpy(dst+COOKIE_AT+16,src+COOKIE_AT-4+w,TOTAL-COOKIE_AT-16);
        return axis_msg_type(dst,TOTAL)==AXIS_MSG_HELLO;
    }
    if (size!=TOTAL && !(COMPACT && size==SHORT)) return 0;
    if (!COMPACT) memcpy(dst,src,TOTAL);
    else {
        size_t width=size-SHORT;
        if (width && same16(src+8)) return 0;
        memcpy(dst,src,8);
        memcpy(dst+8,src+8+width,COOKIE_AT-8);
        memset(dst+COOKIE_AT,0,16);
        if (width) memcpy(dst+COOKIE_AT,src+8,16);
        memcpy(dst+COOKIE_AT+16,src+COOKIE_AT+width,TOTAL-COOKIE_AT-16);
    }
    return axis_msg_type(dst,TOTAL)==AXIS_MSG_HELLO;
}
static void boundaries(void) {
    uint32_t v[]={1,63,64,16383,16384,(1u<<30)-1,1u<<30,UINT32_MAX};
    uint8_t src[TOTAL]={AXIS_MSG_HELLO,AXIS_PROTOCOL_VERSION},wire[TOTAL],dst[TOTAL];
    for (unsigned j=0;j<sizeof v/sizeof v[0];j++) {
        for (unsigned i=0;i<4;i++) src[4+i]=(uint8_t)(v[j]>>(8*i));
        size_t size=encode_hello(wire,src);
        REQUIRE(size==SHORT-4+width_for(v[j]));
        REQUIRE(decode_hello(dst,wire,size) && !memcmp(src,dst,TOTAL));
        for (unsigned w=2;w<=8;w*=2) if (w>width_for(v[j])) {
            integer(wire+4,v[j],w);
            REQUIRE(!decode_hello(dst,wire,SHORT-4+w));
        }
    }
    wire[4]=193;
    REQUIRE(!decode_hello(dst,wire,SHORT+4));
}
static void checks(node *n,axis_endpoint e,uint8_t *wire,size_t size) {
    uint8_t msg[TOTAL];
    bits+=8*size;
    for (size_t j=0;j<size*8;j++) {
        wire[j/8]^=1u<<(j%8);
        if (decode_hello(msg,wire,size)) {
            axis_out answer;
            int rc;
            axis_device_control(&n->d,now(),1,msg,TOTAL,&e,&answer,&rc);
            REQUIRE(rc && !answer.len);
        }
        wire[j/8]^=1u<<(j%8);
    }
    uint8_t adjusted[TOTAL+1]={0};
    memcpy(adjusted,wire,size);
    for (size_t len=0;len<=TOTAL+1;len++) {
        if (len==size || !decode_hello(msg,adjusted,len)) continue;
        // Some truncations have a valid shorter grammar. Require rejection
        // by the admission check before any response or key exchange.
        axis_out answer;
        int rc;
        axis_device_control(&n->d,now(),1,msg,TOTAL,&e,&answer,&rc);
        REQUIRE(rc && !answer.len);
    }
    if (!COMPACT) REQUIRE(!decode_hello(msg,wire,SHORT));
    else if (size<TOTAL) {
        uint8_t alt[TOTAL]={0};
        REQUIRE(decode_hello(msg,wire,size));
        memcpy(alt,msg,8);
        memcpy(alt+24,msg+8,COOKIE_AT-8);
        memcpy(alt+COOKIE_AT+16,msg+COOKIE_AT+16,TOTAL-COOKIE_AT-16);
        REQUIRE(!decode_hello(msg,alt,TOTAL));
    } else {
        uint8_t alt[TOTAL];
        REQUIRE(decode_hello(msg,wire,size));
        memset(msg+COOKIE_AT,0,16);
        size_t len=encode_hello(alt,msg);
        REQUIRE(decode_hello(msg,alt,len));
        axis_out answer;
        int rc;
        axis_device_control(&n->d,now(),1,msg,TOTAL,&e,&answer,&rc);
        REQUIRE(rc && !answer.len);
    }
}
static int exchange(node *a,node *b,int busy,int test,int warm) {
    axis_out o={0};
    initiate(&a->d,a->p,now(),&o);
    REQUIRE(o.len==TOTAL);
    int challenged=0;
    for (;;) {
        uint8_t wire[1500],decoded[TOTAL];
        size_t n=encode_hello(wire,o.msg);
        REQUIRE(n<=1232 && decode_hello(decoded,wire,n) && !memcmp(decoded,o.msg,TOTAL));
        if (VARIABLE && !challenged) {
            REQUIRE(n>=SHORT-3 && n<=SHORT+4);
            widths[n-(SHORT-4)]++;
        }
        put(a->fd,o.to,wire,n);
        struct sockaddr_in src;
        socklen_t len=sizeof src;
        struct pollfd f={b->fd,POLLIN,0};
        REQUIRE(poll(&f,1,3000)==1);
        ssize_t got=recvfrom(b->fd,wire,sizeof wire,0,(void *)&src,&len);
        REQUIRE(got==(ssize_t)n && decode_hello(decoded,wire,n));
        axis_endpoint e=endpoint(src);
        if (!test && !warm && busy) checks(b,e,wire,n);
        int rc;
        axis_device_control(&b->d,now(),busy,decoded,TOTAL,&e,&o,&rc);
        REQUIRE(o.len && o.len<=1232);
        put(b->fd,o.to,o.msg,o.len);
        if (rc==AXIS_HS_OK) break;
        REQUIRE(rc==AXIS_HS_ECOOKIE && !challenged++);
        f.fd=a->fd;
        REQUIRE(poll(&f,1,3000)==1);
        len=sizeof src;
        got=recvfrom(a->fd,wire,sizeof wire,0,(void *)&src,&len);
        REQUIRE(got==AXIS_COOKIE_LEN);
        e=endpoint(src);
        axis_device_control(&a->d,now(),0,wire,got,&e,&o,&rc);
        REQUIRE(!rc && o.len==TOTAL);
    }
    take(a,AXIS_MSG_RESP,0,NULL);
    take(b,AXIS_MSG_CONF,0,NULL);
    take(a,AXIS_MSG_DATA,0,NULL);
    payload(a,11,NULL); take(b,AXIS_MSG_DATA,11,NULL);
    payload(b,22,NULL); take(a,AXIS_MSG_DATA,22,NULL);
    return challenged;
}
int main(void) {
    if (VARIABLE) boundaries();
    for (int busy=0;busy<=1;busy++) {
        bits=0;
        memset(widths,0,sizeof widths);
        int first=0,again=0;
        confirm_busy=busy;
        for (int i=0;i<N;i++) {
            profile x={0},y={0};
            REQUIRE(!axis_randombytes(x.seed,32) && !axis_randombytes(y.seed,32));
            REQUIRE(!axis_randombytes(x.pair,32));
            memcpy(y.pair,x.pair,32);
            axis_node_id(x.remote,y.seed);
            axis_node_id(y.remote,x.seed);
            axis_endpoint l={0},r={0};
            int a=bind_local(&l),b=bind_local(&r);
            node client,hub;
            start(&client,a,&x,&r);
            start(&hub,b,&y,NULL);
            first+=exchange(&client,&hub,busy,i,0);
            again+=exchange(&client,&hub,busy,i,1);
            REQUIRE(client.p->handshakes==2 && hub.p->handshakes==2);
            axis_device_free(&client.d);
            axis_device_free(&hub.d);
            close(a); close(b);
            axis_wipe(&x,sizeof x); axis_wipe(&y,sizeof y);
        }
        REQUIRE(first==busy*N && again==(AXIS_PROTOCOL_VERSION==246?0:busy*N));
        printf("version=%d busy=%d setups=%d delivered=%d first_challenges=%d repeat_challenges=%d hello_bytes=%d retry_bytes=%d hello_bit_checks=%d\n",
           AXIS_PROTOCOL_VERSION,busy,2*N,4*N,first,again,VARIABLE?-1:COMPACT?SHORT:TOTAL,busy?TOTAL:0,bits);
        if (VARIABLE) printf("first_lengths 1213=%d 1214=%d 1216=%d 1220=%d\n",
                             widths[1],widths[2],widths[4],widths[8]);
    }
    return 0;
}
