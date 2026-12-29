// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// axis for Windows: the AXIS engine over the kernel data path (D011). The device layer
// (handshakes, rekeys, timers, paths, RESET) runs here, as in axis's kernel mode on Linux
// (kmode_core.h, shared); the driver (platform/windows/kmod) seals and opens data. The adapter
// is the driver's "AXIS Tunnel"; addresses and routes go to it through the IP Helper API.
//   axis -f -                             for a controller: the interface on standard input (conf.h),
//                                             peers over the pipe axis0 (edit.h), the end when the input closes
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

static void name_of(const char *, char *, size_t);

static uint64_t now_ns(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (uint64_t)((double)t.QuadPart * 1e9 / (double)f.QuadPart);
}

#include "status.h"
#include "edit.h"
#include "status_win.h"

// ---- IOCTL transport of km->cmd: one overlapped handle, commands waited for ----
typedef struct { HANDLE h; OVERLAPPED ev; axis_kif_event e; } km_nt;

static int km_nt_cmd(km *k, int c, const void *body, int len, void *reply, int rlen) {
    km_nt *t = k->tp;
    OVERLAPPED o = { 0 };
    DWORD got = 0;
    o.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    BOOL ok = DeviceIoControl(t->h, AXIS_IOC_KIF(c), (void *)body, (DWORD)len, reply, (DWORD)rlen, &got, &o);
    if (!ok && GetLastError() == ERROR_IO_PENDING) ok = GetOverlappedResult(t->h, &o, &got, TRUE);
    int error = ok ? 0 : -(int)GetLastError();
    CloseHandle(o.hEvent);
    return error;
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

static int prefix_of(const char *s, SOCKADDR_INET *ip, UINT8 *len) { // an address of either family, with or without /n
    char b[64];
    snprintf(b, sizeof b, "%s", s);
    char *sl = strchr(b, '/');
    int v6 = !!strchr(b, ':'), max = v6 ? 128 : 32, n = max;
    if (sl) *sl = 0, n = atoi(sl + 1);
    memset(ip, 0, sizeof *ip);
    ip->si_family = v6 ? AF_INET6 : AF_INET;
    if (n < 0 || n > max || inet_pton(ip->si_family, b, v6 ? (void *)&ip->Ipv6.sin6_addr : &ip->Ipv4.sin_addr) != 1) return -1;
    *len = (UINT8)n;
    return 0;
}

static void net_up(conf *cf) {
    for (int i = 0; i < cf->naddr && g_naddr < 8; i++) {
        MIB_UNICASTIPADDRESS_ROW *r = &g_addr[g_naddr];
        InitializeUnicastIpAddressEntry(r);
        r->InterfaceLuid = g_luid, r->DadState = IpDadStatePreferred; // nobody else on the link
        if (prefix_of(cf->addr[i], &r->Address, &r->OnLinkPrefixLength)) { fprintf(stderr, "axis: bad Address %s\n", cf->addr[i]); continue; }
        DWORD e = CreateUnicastIpAddressEntry(r);
        if (e && e != ERROR_OBJECT_ALREADY_EXISTS) fprintf(stderr, "axis: address %s: error %lu\n", cf->addr[i], e);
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
            r->NextHop.si_family = r->DestinationPrefix.Prefix.si_family, r->Metric = 0, r->Protocol = MIB_IPPROTO_NETMGMT;
            DWORD e = CreateIpForwardEntry2(r);
            if (e && e != ERROR_OBJECT_ALREADY_EXISTS) fprintf(stderr, "axis: route %s: error %lu\n", t, e);
            else g_nroute++;
        }
    }
}

static void net_down(void) {
    while (g_nroute) DeleteIpForwardEntry2(&g_route[--g_nroute]);
    while (g_naddr) DeleteUnicastIpAddressEntry(&g_addr[--g_naddr]);
}

static HANDLE g_stop; // manual-reset event: Ctrl-C, or the service manager's STOP
static BOOL WINAPI on_ctrl(DWORD t) { (void)t; SetEvent(g_stop); return TRUE; }

// The controller holds our standard input open: the interface ends with it, however it ends.
static DWORD WINAPI controller(void *arg) {
    char b;
    DWORD n;
    while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), &b, 1, &n, NULL) && n) ;
    SetEvent(g_stop);
    return arg != NULL;
}

#include "wintun_io.h"
static int run(const char *path, int (*load_conf)(const char *, conf *), void (*ready)(void)) {
    static conf cf;
    static axis_device dev;
    static char *aips[TUN_PEERS];
    static uint64_t ptx[TUN_PEERS], prx[TUN_PEERS];
    static axis_aip allowed;
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    char name[128];
    name_of(path, name, sizeof name);
    int retry = 0;
restart:
    if (load_conf(path, &cf)) return 2;
    if (cf.controlled) CloseHandle(CreateThread(NULL, 0, controller, NULL, 0, NULL));
    if (retry) leave_kernel(&cf, USER_NO_DRIVER);
    select_path_mode(&cf);
    km_nt t = { 0 };
    km k = { .cmd = km_nt_cmd, .tp = &t, .dev = &dev, .load = { .limit = handshake_capacity() / 2 }, .aips = aips,
             .aip = &allowed, .controlled = cf.controlled, .ptx = ptx, .prx = prx };
    axis_kif_dev d = { .port = (uint16_t)(cf.port ? cf.port : 51820), .version = AXIS_KIF_VERSION };
    int rc = 1;
    if (cf.kernel != PATH_USER) {
        t.h = CreateFileW(AXIS_IOC_DEVICE, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
        if (t.h == INVALID_HANDLE_VALUE || find_adapter(&g_luid) || km_nt_cmd(&k, AXIS_KIF_SET_DEV, &d, sizeof d, NULL, 0)) {
            if (t.h != INVALID_HANDLE_VALUE) CloseHandle(t.h);
            t.h = NULL;
            if (cf.kernel == PATH_KERNEL) { fprintf(stderr, "AXIS: tunnel failed, check driver, adapter and port\n"); return 1; }
            leave_kernel(&cf, USER_NO_DRIVER);
        }
    }
    if (axis_device_init(&dev, cf.priv, cf.controlled ? TUN_PEERS : (size_t)cf.npeers)) { fprintf(stderr, "bad private key\n"); return 1; }
    dev.export_keys = cf.kernel != PATH_USER; // the driver gets the session keys
    axis_wipe(cf.priv, 32);
    for (int i = 0; i < cf.npeers; i++) {
        peer_cfg *pc = &cf.peer[i];
        char eps[256], ips[512], *sv;
        snprintf(eps, sizeof eps, "%s", pc->eps), snprintf(ips, sizeof ips, "%s", pc->aips);
        axis_dpeer *dp = axis_device_add_peer(&dev, pc->pub, pc->has_psk ? pc->psk : NULL, NULL);
        axis_wipe(pc->psk, 32);
        if (!dp) { fprintf(stderr, "peer %d: check node ID and unique nonzero pair secret\n", i); return 1; }
        int first = 1;
        for (char *h = strtok_s(eps, ", ", &sv); h; h = strtok_s(NULL, ", ", &sv), first = 0) {
            struct sockaddr_in6 sa;
            axis_endpoint e;
            if (resolve(h, &sa, 0)) { fprintf(stderr, "peer %d: cannot resolve %s\n", i, h); return 2; }
            memset(&e, 0, sizeof e);
            e.len = sizeof sa, memcpy(e.b, &sa, sizeof sa);
            if (first) dp->ep = e, dp->have_ep = 1;
            if (strchr(pc->eps, ',') && axis_device_add_path(&dev, dp, &e)) { fprintf(stderr, "peer %d: too many paths\n", i); return 2; }
        }
        dp->keepalive_ns = (uint64_t)pc->keepalive * 1000000000ULL;
        aips[i] = _strdup(pc->aips);
        for (char *a = strtok_s(ips, ", ", &sv); a; a = strtok_s(NULL, ", ", &sv)) // both data paths route by it
            if (axis_aip_add(&allowed, a, dp)) { fprintf(stderr, "peer %d: bad allowed prefix %s\n", i, a); return 2; }
    }
    k.npeers = cf.npeers;
    if (cf.kernel == PATH_USER) {
        k.cmd = NULL;
        rc = user_run(&cf, &k, name, ready);
        goto cleanup;
    }
    t.ev.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!t.ev.hEvent) goto cleanup;
    static status_pipe pipe;
    int serving = status_open(&pipe, name);
    if (!serving) fprintf(stderr, "axis: status unavailable for %s\n", name);
    if (!serving && cf.controlled) goto cleanup; // no way to give it a peer
    net_up(&cf);
    fprintf(stderr, "axis: kernel data path, port %u, %d peer(s)\n", d.port, cf.npeers);
    if (ready) ready();
    uint64_t now = now_ns(), next = now + 100000000ULL;
    km_start(&k, now);
    rc = 0;
    if (km_nt_arm(&t)) { fprintf(stderr, "axis: events: error %lu\n", GetLastError()); rc = 1; }
    HANDLE hs[] = { g_stop, t.ev.hEvent, pipe.io.hEvent };
    while (!rc && !k.failed) {
        DWORD wait = (DWORD)((next > now ? next - now : 0) / 1000000ULL);
        DWORD r = WaitForMultipleObjects(serving ? 3 : 2, hs, FALSE, wait);
        if (r == WAIT_OBJECT_0) break;
        if (r == WAIT_FAILED) { rc = 1; break; }
        if (r == WAIT_OBJECT_0 + 1) {
            DWORD got = 0;
            if (!GetOverlappedResult(t.h, &t.ev, &got, FALSE)) { fprintf(stderr, "axis: events: error %lu\n", GetLastError()); rc = 1; break; }
            km_event(&k, &t.e, now_ns());
            if (km_nt_arm(&t)) { rc = 1; break; }
        }
        now = now_ns();
        if (r == WAIT_OBJECT_0 + 2) status_complete(&pipe, &k, d.port, now);
        else if (serving && pipe.deadline && now >= pipe.deadline) {
            status_cancel(&pipe);
            status_listen(&pipe);
        }
        if (now >= next) km_tick(&k, now), next = now + 100000000ULL;
    }
    if (serving) {
        status_cancel(&pipe);
        CloseHandle(pipe.h);
        CloseHandle(pipe.io.hEvent);
    }
    if (k.failed) rc = 1, fprintf(stderr, "axis: kernel data path stopped: driver command failed\n");
    CancelIoEx(t.h, &t.ev);
    DWORD ignored;
    GetOverlappedResult(t.h, &t.ev, &ignored, TRUE);
    net_down();
    for (int i = 0; i < k.npeers; i++) // the driver forgets our keys: nothing is sealed for a session that is gone
        for (int j = 0; j < AXIS_KIF_KEYS; j++)
            if (k.keys[i][j]) {
                axis_kif_txkey x = { .peer = (uint32_t)i, .local_index = k.keys[i][j] };
                km_nt_cmd(&k, AXIS_KIF_DEL_KEY, &x, sizeof x, NULL, 0);
            }
cleanup:
    if (t.ev.hEvent) CloseHandle(t.ev.hEvent);
    if (t.h) CloseHandle(t.h);
    axis_device_free(&dev);
    axis_aip_free(&allowed);
    for (int i = 0; i < k.npeers; i++) free(aips[i]), aips[i] = NULL;
    if (rc && cf.kernel == PATH_AUTO && WaitForSingleObject(g_stop, 0) == WAIT_TIMEOUT) {
        if (cf.controlled) return 75; // EX_TEMPFAIL, as on Unix: start over and set the peers again
        retry = 1;
        goto restart;
    }
    if (rc) fprintf(stderr, "AXIS: tunnel failed, check driver, adapter and port\n");
    WSACleanup();
    fprintf(stderr, "axis: stopped\n");
    return rc;
}

static void name_of(const char *path, char *name, size_t n) { // C:\x\wg0.conf -> wg0
    if (!strcmp(path, "-")) path = "axis0"; // as on Linux
    const char *b = strrchr(path, '\\'), *f = strrchr(path, '/');
    b = b > f ? b : f;
    snprintf(name, n, "%s", b ? b + 1 : path);
    char *dot = strrchr(name, '.');
    if (dot) *dot = 0;
}

static int axis_engine(int argc, char **argv, int (*load_conf)(const char *, conf *)) {
    if (argc == 3 && !_stricmp(argv[1], "show")) return show(argv[2]);
    if (argc != 3 || strcmp(argv[1], "-f")) { fprintf(stderr, "usage: axis -f - | show NAME   (as administrator)\n"); return 2; }
    g_stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_stop) return 1;
    SetConsoleCtrlHandler(on_ctrl, TRUE);
    return run(argv[2], load_conf, NULL);
}
