// axis-tun: minimal point-to-point tunnel over the AXIS data plane, STATIC KEYS (no handshake).
// Lab tool for D001 step 1: proves the data plane end to end and gives a first comparison
// with WireGuard. NOT for real use: no handshake, no forward secrecy, no rekey.
//
// Counter safety without a handshake: the first counter of each run is the wall clock in
// nanoseconds, so a restarted sender never reuses a (key, counter) pair as long as the
// clock does not go backwards. The handshake (next step) replaces this.
//
//   axis-tun genkey > tun.key                       # 64 random bytes, hex
//   axis-tun -k tun.key -r i -p HOST:PORT -a 10.77.0.1 -P 10.77.0.2 [-l PORT]
//   axis-tun -k tun.key -r r -l PORT      -a 10.77.0.2 -P 10.77.0.1
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#include "axis/dataplane.h"

#if defined(__APPLE__)
#include <net/if_utun.h>
#include <sys/kern_control.h>
#include <sys/sys_domain.h>
#define TUN_PI 4 // utun prepends a 4-byte address family
#else
#include <linux/if.h>
#include <linux/if_tun.h>
#define TUN_PI 0
#endif

#define BATCH 64
#define BUFSZ 2048
#define MTU 1420

static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }
static void die(const char *m) { perror(m); exit(1); }

static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static void load_key(const char *path, uint8_t k[64]) {
    FILE *f = fopen(path, "r");
    if (!f) die(path);
    char s[256] = {0};
    if (!fgets(s, sizeof s, f)) die("read key");
    fclose(f);
    for (int i = 0; i < 64; i++) {
        int h = hexval(s[2 * i]), l = hexval(s[2 * i + 1]);
        if (h < 0 || l < 0) { fprintf(stderr, "key file must hold 128 hex chars\n"); exit(1); }
        k[i] = (uint8_t)(h << 4 | l);
    }
}

static int genkey(void) {
    uint8_t k[64];
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0 || read(fd, k, 64) != 64) die("urandom");
    close(fd);
    for (int i = 0; i < 64; i++) printf("%02x", k[i]);
    printf("\n");
    return 0;
}

static int tun_open(char *name, size_t nlen) {
#if defined(__APPLE__)
    int fd = socket(PF_SYSTEM, SOCK_DGRAM, SYSPROTO_CONTROL);
    if (fd < 0) die("socket(utun)");
    struct ctl_info ci = {0};
    strlcpy(ci.ctl_name, UTUN_CONTROL_NAME, sizeof ci.ctl_name);
    if (ioctl(fd, CTLIOCGINFO, &ci) < 0) die("CTLIOCGINFO");
    struct sockaddr_ctl sc = {.sc_len = sizeof sc, .sc_family = AF_SYSTEM, .ss_sysaddr = AF_SYS_CONTROL, .sc_id = ci.ctl_id, .sc_unit = 0};
    if (connect(fd, (struct sockaddr *)&sc, sizeof sc) < 0) die("connect(utun)");
    socklen_t l = (socklen_t)nlen;
    if (getsockopt(fd, SYSPROTO_CONTROL, UTUN_OPT_IFNAME, name, &l) < 0) die("UTUN_OPT_IFNAME");
#else
    int fd = open("/dev/net/tun", O_RDWR);
    if (fd < 0) die("/dev/net/tun");
    struct ifreq ifr = {0};
    ifr.ifr_flags = IFF_TUN | IFF_NO_PI;
    strncpy(ifr.ifr_name, "axis%d", IFNAMSIZ - 1);
    if (ioctl(fd, TUNSETIFF, &ifr) < 0) die("TUNSETIFF");
    snprintf(name, nlen, "%s", ifr.ifr_name);
#endif
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    return fd;
}

static int run(const char *cmd) {
    int rc = system(cmd);
    if (rc != 0) fprintf(stderr, "axis-tun: command failed (%d): %s\n", rc, cmd);
    return rc;
}

static void configure(const char *ifn, const char *addr, const char *peer) {
    char cmd[512];
#if defined(__APPLE__)
    snprintf(cmd, sizeof cmd, "ifconfig %s inet %s %s mtu %d up", ifn, addr, peer, MTU);
    if (run(cmd)) exit(1);
#else
    snprintf(cmd, sizeof cmd, "ifconfig %s %s pointopoint %s mtu %d up", ifn, addr, peer, MTU);
    if (run(cmd)) exit(1);
#endif
}

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "genkey")) return genkey();
    const char *keyf = NULL, *role = NULL, *peer = NULL, *addr = NULL, *paddr = NULL;
    int lport = 0, opt;
    while ((opt = getopt(argc, argv, "k:r:p:l:a:P:")) != -1) {
        if (opt == 'k') keyf = optarg;
        else if (opt == 'r') role = optarg;
        else if (opt == 'p') peer = optarg;
        else if (opt == 'l') lport = atoi(optarg);
        else if (opt == 'a') addr = optarg;
        else if (opt == 'P') paddr = optarg;
    }
    if (!keyf || !role || !addr || !paddr || (role[0] != 'i' && role[0] != 'r') || (role[0] == 'i' && !peer) || (role[0] == 'r' && !lport)) {
        fprintf(stderr, "usage: axis-tun genkey | axis-tun -k KEY -r i|r [-p HOST:PORT] [-l PORT] -a LOCAL_IP -P PEER_IP\n");
        return 2;
    }
    int ini = role[0] == 'i';
    uint8_t k[64];
    load_key(keyf, k);
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    uint64_t first = (uint64_t)now.tv_sec * 1000000000ULL + (uint64_t)now.tv_nsec;
    axis_keypair kp;
    if (axis_keypair_init(&kp, ini ? k : k + 32, ini ? k + 32 : k, ini ? 1 : 2, ini ? 2 : 1, first)) die("keypair");
    memset(k, 0, sizeof k);

    int us = socket(AF_INET, SOCK_DGRAM, 0);
    if (us < 0) die("socket");
    int big = 4 << 20;
    setsockopt(us, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    setsockopt(us, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    struct sockaddr_in la = {.sin_family = AF_INET, .sin_port = htons((uint16_t)lport)};
#if defined(__APPLE__)
    la.sin_len = sizeof la;
#endif
    if (bind(us, (struct sockaddr *)&la, sizeof la) < 0) die("bind");
    fcntl(us, F_SETFL, fcntl(us, F_GETFL) | O_NONBLOCK);
    struct sockaddr_in pa = {0};
    int have_peer = 0;
    if (peer) {
        char host[128];
        snprintf(host, sizeof host, "%s", peer);
        char *colon = strrchr(host, ':');
        if (!colon) { fprintf(stderr, "peer must be HOST:PORT\n"); return 2; }
        *colon = 0;
        struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM}, *res;
        if (getaddrinfo(host, colon + 1, &hints, &res)) { fprintf(stderr, "cannot resolve %s\n", peer); return 1; }
        memcpy(&pa, res->ai_addr, sizeof pa);
        freeaddrinfo(res);
        have_peer = 1;
    }

    char ifn[64] = {0};
    int tf = tun_open(ifn, sizeof ifn);
    configure(ifn, addr, paddr);
    fprintf(stderr, "axis-tun: %s %s, aead %s, udp :%d%s%s\n", ifn, ini ? "initiator" : "responder",
            axis_aead_impl(), ntohs(la.sin_port), peer ? " -> " : "", peer ? peer : "");
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    static uint8_t mem[BATCH][BUFSZ];
    axis_buf bufs[BATCH];
    uint8_t st[BATCH];
    struct sockaddr_in from[BATCH];
    uint64_t tx_pk = 0, rx_pk = 0, rx_bad = 0, tx_by = 0, rx_by = 0;
    struct pollfd pf[2] = {{.fd = tf, .events = POLLIN}, {.fd = us, .events = POLLIN}};

    while (!g_stop) {
        if (poll(pf, 2, 500) < 0) { if (errno == EINTR) continue; die("poll"); }
        // TUN -> seal -> UDP
        if (pf[0].revents & POLLIN) {
            size_t n = 0;
            while (n < BATCH) {
                uint8_t *p = mem[n];
                ssize_t r = read(tf, p + AXIS_HDR_LEN - TUN_PI, BUFSZ - AXIS_OVERHEAD);
                if (r <= TUN_PI) break;
                bufs[n] = (axis_buf){p, (uint32_t)(r - TUN_PI), BUFSZ};
                n++;
            }
            if (n && have_peer) {
                size_t s = axis_seal_batch(&kp, bufs, n);
#if defined(__linux__)
                struct mmsghdr mh[BATCH];
                struct iovec iv[BATCH];
                for (size_t i = 0; i < s; i++) {
                    iv[i] = (struct iovec){bufs[i].data, bufs[i].len};
                    mh[i] = (struct mmsghdr){.msg_hdr = {.msg_name = &pa, .msg_namelen = sizeof pa, .msg_iov = &iv[i], .msg_iovlen = 1}};
                    tx_by += bufs[i].len;
                }
                for (size_t off = 0; off < s;) {
                    int w = sendmmsg(us, mh + off, (unsigned)(s - off), 0);
                    if (w <= 0) break;
                    off += (size_t)w;
                }
#else
                for (size_t i = 0; i < s; i++) {
                    sendto(us, bufs[i].data, bufs[i].len, 0, (struct sockaddr *)&pa, sizeof pa);
                    tx_by += bufs[i].len;
                }
#endif
                tx_pk += s;
            }
        }
        // UDP -> open -> TUN
        if (pf[1].revents & POLLIN) {
            size_t n = 0;
#if defined(__linux__)
            struct mmsghdr mh[BATCH];
            struct iovec iv[BATCH];
            for (int i = 0; i < BATCH; i++) {
                iv[i] = (struct iovec){mem[i], BUFSZ};
                mh[i] = (struct mmsghdr){.msg_hdr = {.msg_name = &from[i], .msg_namelen = sizeof from[i], .msg_iov = &iv[i], .msg_iovlen = 1}};
            }
            int r = recvmmsg(us, mh, BATCH, MSG_DONTWAIT, NULL);
            for (int i = 0; i < r; i++) bufs[n++] = (axis_buf){mem[i], mh[i].msg_len, BUFSZ};
#else
            while (n < BATCH) {
                socklen_t fl = sizeof from[n];
                ssize_t r = recvfrom(us, mem[n], BUFSZ, 0, (struct sockaddr *)&from[n], &fl);
                if (r <= 0) break;
                bufs[n] = (axis_buf){mem[n], (uint32_t)r, BUFSZ};
                n++;
            }
#endif
            if (n) {
                for (size_t i = 0; i < n; i++) rx_by += bufs[i].len;
                axis_open_batch(&kp, bufs, n, st);
                for (size_t i = 0; i < n; i++) {
                    if (st[i] != AXIS_OK) { rx_bad++; continue; }
                    // roaming: the peer is wherever the latest authenticated packet came from
                    pa = from[i];
                    have_peer = 1;
                    uint8_t *p = bufs[i].data + AXIS_HDR_LEN - TUN_PI;
#if defined(__APPLE__)
                    uint32_t fam = htonl((p[TUN_PI] >> 4) == 6 ? AF_INET6 : AF_INET);
                    memcpy(p, &fam, 4);
#endif
                    if (write(tf, p, bufs[i].len + TUN_PI) < 0 && errno != EAGAIN) perror("write tun");
                    rx_pk++;
                }
            }
        }
    }
    fprintf(stderr, "axis-tun: tx %llu pkts %llu B, rx %llu pkts %llu B, rejected %llu\n", (unsigned long long)tx_pk,
            (unsigned long long)tx_by, (unsigned long long)rx_pk, (unsigned long long)rx_by, (unsigned long long)rx_bad);
    axis_keypair_wipe(&kp);
    return 0;
}
