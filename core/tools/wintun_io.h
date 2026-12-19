// AXIS Core Windows fallback. Wintun supplies only the layer-3 interface.
#include <wintun.h>
#include "capacity.h"
#include "axis/allowedips.h"

static void udp_write(SOCKET s, const axis_endpoint *to, const uint8_t *data, size_t n) {
    sendto(s, (const char *)data, (int)n, 0, (const struct sockaddr *)to->b, to->len);
}
static void udp_emit(void *ctx, const axis_out *o) {
    if (o->len) udp_write(*(SOCKET *)ctx, &o->to, o->msg, o->len);
}

static int user_run(conf *cf, km *k, const char *name, int retry) {
    HMODULE dll = LoadLibraryExW(L"wintun.dll", NULL, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) { fprintf(stderr, "AXIS Core: missing Wintun runtime\n"); return 1; }
#define LOAD(type, fn) WINTUN_##type##_FUNC *fn = (void *)GetProcAddress(dll, "Wintun" #fn); if (!fn) return 1
    LOAD(CREATE_ADAPTER, CreateAdapter);
    LOAD(CLOSE_ADAPTER, CloseAdapter);
    LOAD(GET_ADAPTER_LUID, GetAdapterLUID);
    LOAD(START_SESSION, StartSession);
    LOAD(END_SESSION, EndSession);
    LOAD(GET_READ_WAIT_EVENT, GetReadWaitEvent);
    LOAD(RECEIVE_PACKET, ReceivePacket);
    LOAD(RELEASE_RECEIVE_PACKET, ReleaseReceivePacket);
    LOAD(ALLOCATE_SEND_PACKET, AllocateSendPacket);
    LOAD(SEND_PACKET, SendPacket);
#undef LOAD
    fprintf(stderr, "AXIS Core: userspace data path (%s)\n", user_reason_name[cf->why]);
    int rc = 1;
    axis_aip allowed = {0};
    axis_device *dev = k->dev;
    int port = cf->port ? cf->port : 51820;
    SOCKET s = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    WSAEVENT event = WSACreateEvent();
    DWORD off = 0;
    struct sockaddr_in6 local = { .sin6_family = AF_INET6, .sin6_port = htons(port) };
    if (setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (char *)&off, sizeof off)) goto done;
    if (bind(s, (struct sockaddr *)&local, sizeof local)) {
        // An older driver can retain its UDP socket after the control handle closes.
        if (!retry || WSAGetLastError() != WSAEADDRINUSE) goto done;
        for (int i = 0; i < k->npeers; i++) if (!dev->peers[i].have_ep) goto done;
        local.sin6_port = 0;
        int len = sizeof local;
        if (bind(s, (struct sockaddr *)&local, len) || getsockname(s, (struct sockaddr *)&local, &len)) goto done;
        port = ntohs(local.sin6_port);
    }
    if (WSAEventSelect(s, event, FD_READ)) goto done;
    for (int i = 0; i < k->npeers; i++) {
        char ips[sizeof cf->peer[i].aips], *save;
        strcpy(ips, k->aips[i]);
        for (char *a = strtok_s(ips, ", ", &save); a; a = strtok_s(NULL, ", ", &save))
            if (axis_aip_add(&allowed, a, &dev->peers[i])) goto done;
    }
    WCHAR label[128];
    swprintf(label, 128, L"AXIS %lu", GetCurrentProcessId());
    WINTUN_ADAPTER_HANDLE adapter = CreateAdapter(label, L"AXIS Core", NULL);
    if (!adapter) goto done;
    GetAdapterLUID(adapter, &g_luid);
    WINTUN_SESSION_HANDLE session = StartSession(adapter, WINTUN_MIN_RING_CAPACITY);
    if (!session) { CloseAdapter(adapter); goto done; }
    MIB_IPINTERFACE_ROW row;
    InitializeIpInterfaceEntry(&row);
    row.Family = AF_INET;
    row.InterfaceLuid = g_luid;
    if (GetIpInterfaceEntry(&row)) goto finish;
    row.NlMtu = 1500 - 40 - 8 - AXIS_OVERHEAD;
    row.SitePrefixLength = 0;
    if (SetIpInterfaceEntry(&row)) goto finish;
    net_up(cf);
    static status_pipe pipe;
    int serving = status_open(&pipe, name);
    HANDLE handles[] = {g_stop, event, GetReadWaitEvent(session), pipe.io.hEvent};
    svc_state(SERVICE_RUNNING, 0);
    fprintf(stderr, "AXIS Core: userspace via Wintun, udp :%d\n", port);
    for (int i = 0; i < k->npeers; i++) {
        axis_out out;
        axis_keypair *kp = axis_device_tx(dev, &dev->peers[i], now_ns(), &out);
        if (kp) axis_keypair_put(kp);
        udp_emit(&s, &out);
    }
    uint64_t next = now_ns(), window = next, count = 0, limit = handshake_capacity() / 2;
    int drain = 1;
    uint8_t wire[1500];
    for (;;) {
        uint64_t now = now_ns();
        if (managed_poll) managed_poll(k, &allowed, port);
        if (now >= next) {
            axis_device_tick(dev, now, udp_emit, &s);
            next = now + 100000000ULL;
        }
        if (serving && pipe.deadline && now >= pipe.deadline) {
            status_cancel(&pipe);
            status_listen(&pipe);
        }
        DWORD r = WaitForMultipleObjects(serving ? 4 : 3, handles, FALSE, drain ? 0 : (DWORD)((next - now) / 1000000));
        if (r == WAIT_OBJECT_0) { rc = 0; break; }
        if (r == WAIT_FAILED) break;
        now = now_ns();
        if (serving && WaitForSingleObject(handles[3], 0) == WAIT_OBJECT_0) status_complete(&pipe, k, port, now);
        axis_out out = {0};
        if (r == WAIT_OBJECT_0 + 1) {
            WSANETWORKEVENTS events;
            if (WSAEnumNetworkEvents(s, event, &events)) break;
            axis_endpoint from = {0};
            int len = sizeof from.b;
            int n = recvfrom(s, (char *)wire, sizeof wire, 0, (struct sockaddr *)from.b, &len);
            if (n > 0) {
                from.len = len;
                uint32_t idx;
                if (axis_peek_index(wire, n, &idx)) {
                    int result;
                    if (now - window >= 1000000000ULL) window = now, count = 0;
                    axis_device_control(dev, now, ++count > limit, wire, n, &from, &out, &result);
                } else {
                    axis_dpeer *p;
                    axis_keypair *kp = axis_device_rx(dev, idx, now, &p);
                    if (!kp) axis_device_unknown(dev, idx, &from, now, &out);
                    else {
                        axis_buf b = {wire, n, sizeof wire};
                        uint8_t status;
                        axis_open_batch(kp, &b, 1, &status);
                        uint8_t *ip = wire + AXIS_HDR_LEN;
                        if (status == AXIS_OK && axis_is_frame(ip, b.len)) {
                            axis_device_frame(dev, p, kp, ip, b.len, &from, now, &out);
                            axis_device_rx_ok(dev, p, kp, NULL, now, 0);
                        } else if (status == AXIS_OK && (!b.len || axis_aip_lookup(&allowed, ip, b.len, 1) == p)) {
                            axis_device_rx_ok(dev, p, kp, wire[15] ? NULL : &from, now, b.len != 0);
                            k->prx[p - dev->peers] += n;
                            BYTE *pkt = b.len ? AllocateSendPacket(session, b.len) : NULL;
                            if (pkt) { memcpy(pkt, ip, b.len); SendPacket(session, pkt); }
                        }
                        axis_keypair_put(kp);
                    }
                }
                udp_emit(&s, &out);
            }
        }
        DWORD size;
        BYTE *pkt = ReceivePacket(session, &size);
        drain = pkt != NULL;
        if (!pkt) {
            if (GetLastError() != ERROR_NO_MORE_ITEMS) break;
            continue;
        }
        axis_dpeer *p = axis_aip_lookup(&allowed, pkt, size, 0);
        if (p && size <= sizeof wire - AXIS_OVERHEAD) {
            axis_keypair *kp = axis_device_tx(dev, p, now, &out);
            udp_emit(&s, &out);
            if (kp) {
                axis_endpoint to, alt;
                int paths = axis_device_paths(dev, p, cf->dup, &to, &alt);
                axis_buf b = {wire, size, sizeof wire};
                memcpy(wire + AXIS_HDR_LEN, pkt, size);
                if (paths && axis_seal_batch(kp, &b, 1)) {
                    udp_write(s, &to, wire, b.len);
                    if (paths == 2) udp_write(s, &alt, wire, b.len);
                    k->ptx[p - dev->peers] += b.len;
                }
                axis_keypair_put(kp);
            }
        }
        ReleaseReceivePacket(session, pkt);
    }
    if (serving) { status_cancel(&pipe); CloseHandle(pipe.h); CloseHandle(pipe.io.hEvent); }
    net_down();
finish:
    EndSession(session);
    CloseAdapter(adapter);
done:
    axis_aip_free(&allowed);
    WSACloseEvent(event);
    closesocket(s);
    FreeLibrary(dll);
    return rc;
}
