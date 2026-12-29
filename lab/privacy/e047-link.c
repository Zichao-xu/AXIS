// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Disposable two-process conformance fixture. Both endpoints are specified
// by the operator. A fresh synthetic seed arrives on stdin over a private pipe.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET channel;
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int channel;
#define closesocket close
#endif
#include "axis/device.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define OK(x) do { if (!(x)) { fprintf(stderr,"fixture failed at line %d\n",__LINE__); exit(1); } } while(0)
static channel sock;
static axis_device d;
static axis_dpeer *peer;
static axis_endpoint remote;
static uint64_t stamp;
static int loads,received,starts;
static uint64_t monotonic(void) {
#ifdef _WIN32
    return GetTickCount64()*1000000ULL;
#else
    struct timespec t;
    OK(!clock_gettime(CLOCK_MONOTONIC,&t));
    return (uint64_t)t.tv_sec*1000000000ULL+t.tv_nsec;
#endif
}
static void wait_until(uint64_t target) {
    while (monotonic()<target) {
#ifdef _WIN32
        Sleep(10);
#else
        usleep(10000);
#endif
    }
}
static struct sockaddr_in address(const char *addr,const char *port) {
    long p=strtol(port,NULL,10);
    struct sockaddr_in a={0};
    OK(p>0 && p<65536 && inet_pton(AF_INET,addr,&a.sin_addr)==1);
    a.sin_family=AF_INET; a.sin_port=htons((unsigned short)p);
    return a;
}
static void sendpkt(const void *data,size_t n) {
    OK(n && n<=1232 && send(sock,(const char *)data,(int)n,0)==(int)n);
}
static void control(int type,int busy) {
    uint8_t m[1500];
    int n=recv(sock,(char *)m,sizeof m,0),rc;
    OK(n>0 && axis_msg_type(m,n)==type);
    axis_out o;
    axis_device_control(&d,stamp,busy,m,n,&remote,&o,&rc);
    if (rc==AXIS_HS_ECOOKIE) { OK(busy && o.len==88); loads++; }
    else OK(!rc);
    sendpkt(o.msg,o.len);
}
static void data(int send_it,int expected,int size) {
    uint8_t m[1232]={0},st;
    if (send_it) {
        axis_out o;
        axis_keypair *k=axis_device_tx(&d,peer,stamp,&o);
        OK(k && !o.len);
        memset(m+AXIS_HDR_LEN,expected,size);
        axis_buf b={m,(uint32_t)size,sizeof m};
        OK(axis_seal_batch(k,&b,1)==1);
        axis_keypair_put(k);
        sendpkt(m,b.len);
    } else {
        int n=recv(sock,(char *)m,sizeof m,0);
        uint32_t ix;
        OK(n==size+AXIS_OVERHEAD && !axis_peek_index(m,n,&ix));
        axis_dpeer *p=NULL;
        axis_keypair *k=axis_device_rx(&d,ix,stamp,&p);
        axis_buf b={m,(uint32_t)n,sizeof m};
        OK(k && p==peer && axis_open_batch(k,&b,1,&st)==1 && b.len==(unsigned)size);
        for (int j=0;j<size;j++) OK(m[AXIS_HDR_LEN+j]==expected);
        axis_device_rx_ok(&d,p,k,&remote,stamp,size!=0);
        axis_keypair_put(k);
        received+=!!size;
    }
}
int main(int argc,char **argv) {
    int live=argc==7 && !strcmp(argv[6],"live");
    OK((argc==6 || live) && AXIS_PROTOCOL_VERSION==247);
#ifdef _WIN32
    WSADATA w;
    OK(!WSAStartup(MAKEWORD(2,2),&w));
    DWORD timeout=6000;
#else
    struct timeval timeout={6,0};
#endif
    struct sockaddr_in a=address(argv[2],argv[3]),b=address(argv[4],argv[5]);
    int role=atoi(argv[1]);
    OK(role==0 || role==1);
    sock=socket(AF_INET,SOCK_DGRAM,0);
    OK(!bind(sock,(void *)&a,sizeof a) && !connect(sock,(void *)&b,sizeof b));
    OK(!setsockopt(sock,SOL_SOCKET,SO_RCVTIMEO,(const char *)&timeout,sizeof timeout));
    remote.len=6;
    memcpy(remote.b,&b.sin_addr,4); memcpy(remote.b+4,&b.sin_port,2);
    uint8_t seed[32];
    for (int i=0;i<32;i++) OK(scanf("%2hhx",seed+i)==1);
    puts("ready"); fflush(stdout);
    uint64_t started=monotonic();
    for (int round=0;round<(live?1:8);round++) {
        uint8_t key[3][32],id[32];
        for (uint8_t i=0;i<3;i++) {
            uint8_t label[2]={(uint8_t)round,i};
            axis_hash(key[i],seed,32,label,sizeof label);
        }
        axis_node_id(id,key[1-role]);
        OK(!axis_device_init(&d,key[role],1));
        peer=axis_device_add_peer(&d,id,key[2],&remote);
        axis_wipe(key,sizeof key);
        OK(peer);
        int client=(round%2)==role;
        for (int stage=0;stage<(live?2:3);stage++) {
            int busy=(round+stage)%2;
            stamp=(1ULL+stage*125ULL)*1000000000ULL;
            if (live) stamp=monotonic();
            if (client) {
                axis_out o;
                axis_keypair *old=axis_device_tx(&d,peer,stamp,&o);
                if (old) axis_keypair_put(old);
                OK((old!=NULL)==(stage>0));
                OK(o.len==1232);
                sendpkt(o.msg,o.len);
                if (busy) control(AXIS_MSG_COOKIE,0);
                control(AXIS_MSG_RESP,0);
                data(0,0,0);
            } else {
                if (busy) control(AXIS_MSG_HELLO,1);
                control(AXIS_MSG_HELLO,busy);
                control(AXIS_MSG_CONF,busy);
            }
            OK(peer->cur && !peer->cookie_ns);
            starts++;
            for (int i=0;i<4;i++) {
                int n=(int[]){1,64,512,1200}[i];
                data(client,10+stage,n);
                data(!client,20+stage,n);
            }
            if (live && !stage) {
                uint64_t anchor=monotonic();
                for (int i=1;i<=115;i++) {
                    wait_until(anchor+i*1000000000ULL);
                    stamp=monotonic();
                    data(client,33,512);
                    data(!client,44,512);
                }
                wait_until(anchor+123000000000ULL);
            }
        }
        axis_device_free(&d);
    }
    if (live) {
        OK(received==123 && starts==2 && loads==role);
        printf("elapsed_seconds=%llu\n",(unsigned long long)((monotonic()-started)/1000000000ULL));
    } else OK(received==96 && starts==24 && loads==(role?4:8));
    axis_wipe(seed,sizeof seed);
    closesocket(sock);
#ifdef _WIN32
    WSACleanup();
#endif
    printf("setups=%d received=%d challenges_sent=%d\n",starts,received,loads);
    return 0;
}
