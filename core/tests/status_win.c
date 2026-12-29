// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Driver-free named pipe test. Run elevated, with the matching axis.exe as argv[1].
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <process.h>
#include <stdint.h>
static uint64_t now_ns(void) { return GetTickCount64() * 1000000ULL; }
#include "axis/device.h"
#include "../tools/conf.h"
#include "../tools/kmode_core.h"
#include "../tools/status.h"
#include "../tools/edit.h"
#include "../tools/status_win.h"

static status_pipe server;
static HANDLE stop;
static DWORD WINAPI serve(void *arg) {
    static axis_dpeer peer;
    static axis_device dev;
    dev.peers = &peer;
    peer.cur = peer.slots;
    peer.cur->born_ns = GetTickCount64() * 1000000ULL;
    struct sockaddr_in6 ep = { .sin6_family = AF_INET6, .sin6_port = htons(4321) };
    assert(inet_pton(AF_INET6, "::ffff:192.0.2.2", &ep.sin6_addr) == 1);
    peer.have_ep = 1;
    memcpy(peer.ep.b, &ep, sizeof ep);
    peer.ep.len = sizeof ep;
    peer.path[0].ep = peer.ep;
    peer.path[0].state = AXIS_PATH_UP;
    peer.path[0].srtt_ns = 1500000;
    uint64_t tx = 1024, rx = 2048;
    char *prefix = "192.0.2.1/32";
    km k = { .dev = &dev, .npeers = 1, .ptx = &tx, .prx = &rx, .aips = &prefix };
    HANDLE hs[] = { stop, server.io.hEvent };
    for (;;) {
        DWORD r = WaitForMultipleObjects(2, hs, FALSE, 100);
        uint64_t now = GetTickCount64() * 1000000ULL;
        if (r == WAIT_OBJECT_0) break;
        if (r == WAIT_OBJECT_0 + 1) status_complete(&server, &k, 1234, now);
        else if (server.deadline && now >= server.deadline) {
            status_cancel(&server);
            status_listen(&server);
        }
    }
    status_cancel(&server);
    return 0;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    WSADATA data;
    assert(!WSAStartup(MAKEWORD(2, 2), &data));
    // A controller's endpoints are addresses, never names; Windows must take both families.
    struct sockaddr_in6 sa, want = { .sin6_family = AF_INET6, .sin6_port = htons(4321) };
    int literal = AI_NUMERICHOST | AI_NUMERICSERV;
    assert(inet_pton(AF_INET6, "::ffff:192.0.2.2", &want.sin6_addr) == 1);
    assert(!resolve("192.0.2.2:4321", &sa, literal) && sa.sin6_port == want.sin6_port && !memcmp(&sa.sin6_addr, &want.sin6_addr, 16));
    assert(!resolve("[2001:db8::2]:4321", &sa, literal) && resolve("localhost:4321", &sa, literal) && resolve("192.0.2.2", &sa, literal));
    stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(status_open(&server, "status-test"));
    status_pipe duplicate = {0};
    assert(!status_open(&duplicate, "status-test"));
    HANDLE th = CreateThread(NULL, 0, serve, NULL, 0, NULL);
    HANDLE client = CreateFileA(PIPE_BASE "status-test", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n;
    assert(WriteFile(client, "get=", 4, &n, NULL));
    assert(!_spawnl(_P_WAIT, argv[1], argv[1], "show", "status-test", NULL));
    CloseHandle(client);
    assert(WaitNamedPipeA(PIPE_BASE "status-test", 1500));
    client = CreateFileA(PIPE_BASE "status-test", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    char buf[1024];
    for (int i = 0; i < 3; i++) {
        assert(WriteFile(client, i == 2 ? "set=" : "get=", 4, &n, NULL));
        assert(WriteFile(client, "1\n\n", 3, &n, NULL));
        assert(ReadFile(client, buf, sizeof buf - 1, &n, NULL));
        buf[n] = 0;
        assert(!strstr(buf, "private_key") && !strstr(buf, "preshared_key"));
        if (i == 2) assert(!strncmp(buf, "errno=", 6) && atoi(buf + 6) == EOPNOTSUPP); // peers from a profile
        else {
            assert(strstr(buf, "tx_bytes=1024\nrx_bytes=2048") && strstr(buf, "errno=0\n\n"));
            assert(strstr(buf, "path_endpoint=192.0.2.2:4321\npath_state=up\npath_rtt_usec=1500"));
            const char *key = "last_handshake_time_sec=";
            char *hs = strstr(buf, key);
            assert(hs && llabs(time(NULL) - atoll(hs + strlen(key))) < 10);
        }
    }
    SetEvent(stop);
    assert(WaitForSingleObject(th, 2000) == WAIT_OBJECT_0);
    CloseHandle(client);
    puts("Windows status PASS");
}
