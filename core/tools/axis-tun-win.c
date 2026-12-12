// axis-tun for Windows: the AXIS service over the kernel data path (D011). The device layer
// (handshakes, rekeys, timers, paths, RESET) runs here, as in axis-tun's kernel mode on Linux
// (kmode_core.h, shared); the driver (platform/windows/kmod) seals and opens data. The adapter
// is the driver's "AXIS Tunnel"; addresses and routes go to it through the IP Helper API.
//   axis-tun -f CONF       (wg-quick's format; run as administrator)
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "axis/device.h"
#include "../../platform/windows/kmod/axis_ioctl.h"
#include "conf.h"
#include "kmode_core.h"

static uint64_t now_ns(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (uint64_t)((double)t.QuadPart * 1e9 / (double)f.QuadPart);
}

// ---- IOCTL transport of km->cmd: one overlapped handle, commands waited for ----
typedef struct { HANDLE h; OVERLAPPED ev; axis_kif_event e; } km_nt;

static int km_nt_cmd(km *k, int c, const void *body, int len, void *reply, int rlen) {
    km_nt *t = k->tp;
    OVERLAPPED o = { 0 };
    DWORD got = 0;
    o.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    BOOL ok = DeviceIoControl(t->h, AXIS_IOC_KIF(c), (void *)body, (DWORD)len, reply, (DWORD)rlen, &got, &o);
    if (!ok && GetLastError() == ERROR_IO_PENDING) ok = GetOverlappedResult(t->h, &o, &got, TRUE);
    CloseHandle(o.hEvent);
    return ok ? 0 : -(int)GetLastError();
}

static int km_nt_arm(km_nt *t) { // a pended read for the next event (inverted call)
    ResetEvent(t->ev.hEvent);
    DWORD got;
    if (DeviceIoControl(t->h, AXIS_IOC_GET_EVENT, NULL, 0, &t->e, sizeof t->e, &got, &t->ev)) { SetEvent(t->ev.hEvent); return 0; }
    return GetLastError() == ERROR_IO_PENDING ? 0 : -1;
}

// ---- the adapter, its addresses and routes ----
static NET_LUID g_luid;
static int g_naddr, g_nroute;
static MIB_UNICASTIPADDRESS_ROW g_addr[8];
static MIB_IPFORWARD_ROW2 g_route[64];

static int find_adapter(NET_LUID *luid) {
    ULONG n = 0;
    GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_ALL_INTERFACES, NULL, NULL, &n);
    IP_ADAPTER_ADDRESSES *a = malloc(n), *p;
    int found = -1;
    if (a && !GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_ALL_INTERFACES, NULL, a, &n))
        for (p = a; p; p = p->Next)
            if (p->Description && !wcscmp(p->Description, L"AXIS Tunnel")) { *luid = p->Luid; found = 0; break; }
    free(a);
    return found;
}

static int prefix_of(const char *s, SOCKADDR_INET *ip, UINT8 *len) { // a.b.c.d[/n] (IPv4 in this phase)
    char b[64];
    snprintf(b, sizeof b, "%s", s);
    char *sl = strchr(b, '/');
    int n = 32;
    if (sl) *sl = 0, n = atoi(sl + 1);
    memset(ip, 0, sizeof *ip);
    ip->si_family = AF_INET;
    if (n < 0 || n > 32 || inet_pton(AF_INET, b, &ip->Ipv4.sin_addr) != 1) return -1;
    *len = (UINT8)n;
    return 0;
}

static void net_up(conf *cf) {
    for (int i = 0; i < cf->naddr && g_naddr < 8; i++) {
        MIB_UNICASTIPADDRESS_ROW *r = &g_addr[g_naddr];
        InitializeUnicastIpAddressEntry(r);
        r->InterfaceLuid = g_luid;
        if (prefix_of(cf->addr[i], &r->Address, &r->OnLinkPrefixLength)) { fprintf(stderr, "axis-tun: Address %s: IPv4 only so far\n", cf->addr[i]); continue; }
        DWORD e = CreateUnicastIpAddressEntry(r);
        if (e && e != ERROR_OBJECT_ALREADY_EXISTS) fprintf(stderr, "axis-tun: address %s: error %lu\n", cf->addr[i], e);
        else g_naddr++;
    }
    if (cf->table_off) return;
    for (int i = 0; i < cf->npeers; i++) {
        char a[512], *sv;
        snprintf(a, sizeof a, "%s", cf->peer[i].aips);
        for (char *t = strtok_s(a, ", ", &sv); t && g_nroute < 64; t = strtok_s(NULL, ", ", &sv)) {
            MIB_IPFORWARD_ROW2 *r = &g_route[g_nroute];
            InitializeIpForwardEntry(r);
            r->InterfaceLuid = g_luid;
            if (prefix_of(t, &r->DestinationPrefix.Prefix, &r->DestinationPrefix.PrefixLength)) continue;
            if (!r->DestinationPrefix.PrefixLength) continue; // never the default route (as on Linux)
            r->NextHop.si_family = AF_INET, r->Metric = 0, r->Protocol = MIB_IPPROTO_NETMGMT;
            DWORD e = CreateIpForwardEntry2(r);
            if (e && e != ERROR_OBJECT_ALREADY_EXISTS) fprintf(stderr, "axis-tun: route %s: error %lu\n", t, e);
            else g_nroute++;
        }
    }
}

static void net_down(void) {
    while (g_nroute) DeleteIpForwardEntry2(&g_route[--g_nroute]);
    while (g_naddr) DeleteUnicastIpAddressEntry(&g_addr[--g_naddr]);
}

static volatile LONG g_stop;
static BOOL WINAPI on_ctrl(DWORD t) { (void)t; InterlockedExchange(&g_stop, 1); return TRUE; }

static int resolve(const char *hostport, struct sockaddr_in6 *out) { // HOST:PORT, IPv4 (mapped)
    char h[256];
    snprintf(h, sizeof h, "%s", hostport);
    char *c = strrchr(h, ':');
    if (!c) return -1;
    *c = 0;
    struct addrinfo hint = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM }, *r;
    if (getaddrinfo(h, c + 1, &hint, &r)) return -1;
    struct sockaddr_in *v4 = (struct sockaddr_in *)r->ai_addr;
    memset(out, 0, sizeof *out);
    out->sin6_family = AF_INET6, out->sin6_port = v4->sin_port;
    ((uint8_t *)&out->sin6_addr)[10] = ((uint8_t *)&out->sin6_addr)[11] = 0xff;
    memcpy((uint8_t *)&out->sin6_addr + 12, &v4->sin_addr, 4);
    freeaddrinfo(r);
    return 0;
}

int main(int argc, char **argv) {
    static conf cf;
    static axis_device dev;
    static char *aips[16];
    static uint64_t ptx[16], prx[16];
    if (argc != 3 || strcmp(argv[1], "-f")) { fprintf(stderr, "usage: axis-tun -f CONF   (Windows: kernel data path, as administrator)\n"); return 2; }
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    if (load_conf(argv[2], &cf)) return 2;
    if (axis_device_init(&dev, cf.priv, (size_t)cf.npeers)) { fprintf(stderr, "bad private key\n"); return 1; }
    dev.export_keys = 1; // the driver gets the session keys
    axis_wipe(cf.priv, 32);
    for (int i = 0; i < cf.npeers; i++) {
        peer_cfg *pc = &cf.peer[i];
        char eps[256], *sv;
        snprintf(eps, sizeof eps, "%s", pc->eps);
        axis_dpeer *dp = axis_device_add_peer(&dev, pc->pub, pc->has_psk ? pc->psk : NULL, NULL);
        axis_wipe(pc->psk, 32);
        if (!dp) { fprintf(stderr, "peer %d: rejected (bad or duplicate key)\n", i); return 1; }
        int first = 1;
        for (char *h = strtok_s(eps, ", ", &sv); h; h = strtok_s(NULL, ", ", &sv), first = 0) {
            struct sockaddr_in6 sa;
            axis_endpoint e;
            if (resolve(h, &sa)) { fprintf(stderr, "peer %d: cannot resolve %s\n", i, h); return 2; }
            memset(&e, 0, sizeof e);
            e.len = sizeof sa, memcpy(e.b, &sa, sizeof sa);
            if (first) dp->ep = e, dp->have_ep = 1;
            if (strchr(pc->eps, ',') && axis_device_add_path(&dev, dp, &e)) { fprintf(stderr, "peer %d: too many paths\n", i); return 2; }
        }
        dp->keepalive_ns = (uint64_t)pc->keepalive * 1000000000ULL;
        aips[i] = _strdup(pc->aips);
    }
    km_nt t = { 0 };
    t.h = CreateFileW(AXIS_IOC_DEVICE, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (t.h == INVALID_HANDLE_VALUE) { fprintf(stderr, "axis-tun: cannot open the AXIS driver (installed? administrator?)\n"); return 1; }
    if (find_adapter(&g_luid)) { fprintf(stderr, "axis-tun: no \"AXIS Tunnel\" adapter\n"); return 1; }
    t.ev.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    km k = { .cmd = km_nt_cmd, .tp = &t, .dev = &dev, .npeers = cf.npeers, .aips = aips, .ptx = ptx, .prx = prx };
    axis_kif_dev d = { .port = (uint16_t)(cf.port ? cf.port : 51820), .version = AXIS_KIF_VERSION };
    int err = km_nt_cmd(&k, AXIS_KIF_SET_DEV, &d, sizeof d, NULL, 0);
    if (err) { fprintf(stderr, "axis-tun: listen port %u: error %d\n", d.port, -err); return 1; }
    SetConsoleCtrlHandler(on_ctrl, TRUE);
    net_up(&cf);
    fprintf(stderr, "axis-tun: kernel data path, port %u, %d peer(s)\n", d.port, cf.npeers);
    uint64_t now = now_ns(), next = now + 100000000ULL;
    km_start(&k, now);
    if (km_nt_arm(&t)) { fprintf(stderr, "axis-tun: events: error %lu\n", GetLastError()); g_stop = 1; }
    while (!g_stop) {
        DWORD wait = (DWORD)((next > now ? next - now : 0) / 1000000ULL);
        if (WaitForSingleObject(t.ev.hEvent, wait) == WAIT_OBJECT_0) {
            DWORD got = 0;
            if (!GetOverlappedResult(t.h, &t.ev, &got, FALSE)) { fprintf(stderr, "axis-tun: events: error %lu\n", GetLastError()); break; }
            km_event(&k, &t.e, now_ns());
            if (km_nt_arm(&t)) break;
        }
        now = now_ns();
        if (now >= next) km_tick(&k, now), next = now + 100000000ULL;
    }
    CancelIoEx(t.h, &t.ev);
    net_down();
    for (int i = 0; i < cf.npeers; i++) // the driver forgets our keys: nothing is sealed for a session that is gone
        for (int j = 0; j < 3; j++)
            if (k.keys[i][j]) {
                axis_kif_txkey x = { .peer = (uint32_t)i, .local_index = k.keys[i][j] };
                km_nt_cmd(&k, AXIS_KIF_DEL_KEY, &x, sizeof x, NULL, 0);
            }
    CloseHandle(t.h);
    axis_device_free(&dev);
    return 0;
}
