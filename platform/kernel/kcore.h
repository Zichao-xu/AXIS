/* SPDX-License-Identifier: MIT OR GPL-2.0 */
/* Kernel data path core (D012): what every kernel driver does the same way, written once. The
 * D011 commands, the peer table (allowed IPs, endpoint, keypairs, counters), sealing a peer's
 * packets and opening received datagrams, with the events for the service. Drivers keep only
 * their I/O: the interface, the UDP socket, the control channel, buffers, queues and timers.
 *
 * The platform supplies kc_os.h (found on its include path), included by kcore.c only:
 *   void *kc_os_alloc(size_t n)                 zeroed, may sleep; NULL on failure
 *   void kc_os_free(void *p, size_t n)
 *   unsigned kc_os_ncpu(void)                   AEAD copies per keypair: callers of kc_seal / kc_open
 *                                               pass a slot below it that no other caller uses meanwhile
 *                                               (Linux, Windows: the CPU; macOS: the worker thread)
 *   KC_SIMD(stmt)                               stmt with the vector registers usable; may skip stmt
 *   kc_wtok kc_os_wlock(kc *), kc_os_wunlock(kc *, kc_wtok)   the writers' side of the table
 *   void kc_os_aip_sync(kc *)                   readers that saw the old allowed IPs are done
 *   void kc_os_retire(kc *, kc_kp *)            kc_kp_free once no reader can hold it
 *   void kc_os_event(kc *, kind, lidx, src, sport, data, len)   an event for the service
 *   void kc_os_ep_changed(kc *, int peer)       a peer's data endpoint changed
 *   int kc_os_bind(kc *, uint16_t port)         listen on a UDP port (host order); 0 or -errno
 *   int kc_os_send(kc *, addr, port, data, len) a datagram from the listening port; 0 or -errno
 * Readers (kc_peer_of, kc_seal, kc_open) run in the platform's read section: RCU on Linux, the
 * adapter lock held shared on Windows and macOS. Addresses and ports are in network order. */
#pragma once
#include "axis/dataplane.h"
#include "axis_kif.h"

#define KC_PEERS 16
#define KC_KEYS 3 /* keypairs a peer holds: the sending one and the ones around a rekey (D011) */

/* errno values, the same on Linux and XNU; Windows maps them */
#define KC_ENOENT 2
#define KC_EIO 5
#define KC_ENOMEM 12
#define KC_ENODEV 19
#define KC_EINVAL 22

typedef struct kc_kp {
    axis_keypair kp;
    void *os_link[2];       /* the platform's deferred free (Linux: struct rcu_head) */
    volatile uint32_t used; /* KEY_USED reported */
    uint32_t ncpu;
    axis_aead *tx, *rx;     /* one copy per CPU each: an axis_aead must not be used by two CPUs at once */
} kc_kp;

typedef struct {
    kc_kp *volatile key[KC_KEYS]; /* received under any of them */
    kc_kp *volatile tx;           /* data is sealed under this one (SET_TX) */
    volatile uint64_t ep;         /* data endpoint: address << 16 | port, as in memory; 0 = none */
    volatile uint32_t naip;
    axis_kif_prefix aip[AXIS_KIF_AIPS];
    volatile uint64_t tx_packets, tx_bytes, rx_packets, rx_bytes, tx_nokey, rx_data;
} kc_peer;

typedef struct kc {
    kc_peer peer[KC_PEERS];
    volatile uint32_t npeers; /* highest configured slot + 1 */
    volatile uint64_t rx_other, rx_frames, rx_auth, rx_bad;
} kc;

/* a received datagram, and what kc_open made of it */
enum { KC_RX_BAD, KC_RX_AUTH, KC_RX_TAKEN, KC_RX_DELIVER };
typedef struct {
    uint8_t *w;      /* the datagram (UDP payload), opened in place */
    uint32_t len;
    uint32_t src;    /* sender */
    uint16_t sport;
    uint8_t verdict; /* BAD / AUTH: drop; TAKEN: given to the service as an event; DELIVER: */
    uint8_t lane;    /* an IP packet of pl bytes at w + AXIS_HDR_LEN, sequence seq on lane */
    uint32_t pl;
    uint64_t seq;
} kc_rx;

int kc_cmd(kc *k, int cmd, void *body, uint32_t len, void *reply, uint32_t *rlen); /* 0 or -errno */
void kc_reset(kc *k);                     /* forget every peer (a new service, or the device goes) */
void kc_kp_free(kc_kp *kp);
int kc_peer_of(kc *k, const uint8_t *ip, uint32_t len);      /* longest prefix; -1: none */
int kc_peer_ready(kc *k, int pi);         /* a send key and an endpoint; counts tx_nokey if not */
size_t kc_seal(kc *k, unsigned slot, int pi, unsigned lane, axis_buf *b, size_t n, uint32_t *addr, uint16_t *port);
void kc_open(kc *k, unsigned slot, kc_rx *r, size_t n);  /* in one vector section */
uint8_t kc_flow_lane(const uint8_t *ip, uint32_t len); /* 1 .. AXIS_LANES - 1: lane 0 is the service's */

/* Only use on complete IP headers. IPv6 counts payload, IPv4 counts the header too. */
static inline uint32_t kc_ip_len(const uint8_t *ip) {
    return ip[0] >> 4 == 6 ? 40u + ((uint32_t)ip[4] << 8) + ip[5] : ((uint32_t)ip[2] << 8) + ip[3];
}

/* atomics on the table */
#if defined(AXIS_NT_KERNEL)
#define kc_ld32(p) ((uint32_t)ReadAcquire((volatile LONG *)(p)))
#define kc_st32(p, v) WriteRelease((volatile LONG *)(p), (LONG)(v))
#define kc_ld64(p) ((uint64_t)ReadAcquire64((volatile LONG64 *)(p)))
#define kc_st64(p, v) WriteRelease64((volatile LONG64 *)(p), (LONG64)(v))
#define kc_add64(p, v) ((void)InterlockedAdd64((volatile LONG64 *)(p), (LONG64)(v)))
#define kc_xchg32(p, v) ((uint32_t)InterlockedExchange((volatile LONG *)(p), (LONG)(v)))
#define kc_ldp(p) ((kc_kp *)ReadPointerAcquire((PVOID volatile *)(p)))
#define kc_stp(p, v) WritePointerRelease((PVOID volatile *)(p), (PVOID)(v))
#define kc_bswap32(x) RtlUlongByteSwap(x)
#define kc_bswap16(x) RtlUshortByteSwap(x)
#else
#define kc_ld32(p) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define kc_st32(p, v) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define kc_ld64(p) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define kc_st64(p, v) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define kc_add64(p, v) ((void)__atomic_fetch_add(p, v, __ATOMIC_RELAXED))
#define kc_xchg32(p, v) __atomic_exchange_n(p, v, __ATOMIC_ACQ_REL)
#define kc_ldp(p) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define kc_stp(p, v) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define kc_bswap32(x) __builtin_bswap32(x)
#define kc_bswap16(x) __builtin_bswap16(x)
#endif
static inline uint64_t kc_ep(uint32_t addr, uint16_t port) { return (uint64_t)addr << 16 | port; }
static inline uint32_t kc_ep_addr(uint64_t ep) { return (uint32_t)(ep >> 16); }
static inline uint16_t kc_ep_port(uint64_t ep) { return (uint16_t)ep; }
