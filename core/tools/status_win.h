/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// Local UAPI, for administrators. One outstanding operation on the service event loop.
// A stalled reader never blocks driver events, rekeys or STOP.
#pragma once
#include <fcntl.h>
#include <io.h>
#include <sddl.h>

#define PIPE_BASE "\\\\.\\pipe\\axis\\"
typedef struct {
    HANDLE h;
    OVERLAPPED io;
    enum { CONNECT, READ_OP, WRITE_OP } phase;
    DWORD used;
    char op[UAPI_OP];
    uint64_t deadline;
    status_reply reply;
} status_pipe;

static void status_listen(status_pipe *p) {
    p->phase = CONNECT;
    p->deadline = p->used = 0;
    DisconnectNamedPipe(p->h);
    ResetEvent(p->io.hEvent);
    if (ConnectNamedPipe(p->h, &p->io) || GetLastError() != ERROR_IO_PENDING)
        SetEvent(p->io.hEvent); // includes a client already connected
}

static int status_open(status_pipe *p, const char *name) {
    char path[MAX_PATH];
    snprintf(path, sizeof path, PIPE_BASE "%s", name);
    SECURITY_ATTRIBUTES sa = { .nLength = sizeof sa };
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA("D:P(A;;GA;;;SY)(A;;GA;;;BA)", SDDL_REVISION_1,
                                                             &sa.lpSecurityDescriptor, NULL)) return 0;
    p->h = CreateNamedPipeA(path, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
                            PIPE_REJECT_REMOTE_CLIENTS, 1, STATUS_CAP, sizeof p->op, 0, &sa);
    LocalFree(sa.lpSecurityDescriptor);
    if (p->h == INVALID_HANDLE_VALUE) return 0;
    p->io.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!p->io.hEvent) { CloseHandle(p->h); return 0; }
    status_listen(p);
    return 1;
}

static void status_cancel(status_pipe *p) {
    DWORD n;
    CancelIoEx(p->h, &p->io);
    GetOverlappedResult(p->h, &p->io, &n, TRUE);
}

static void status_complete(status_pipe *p, km *k, int port, uint64_t now) {
    DWORD n;
    if (p->phase != CONNECT && (!GetOverlappedResult(p->h, &p->io, &n, FALSE) || !n)) return status_listen(p);
    ResetEvent(p->io.hEvent);
    if (p->phase == READ_OP) p->used += n;
    else p->deadline = now + 500000000ULL; // five service ticks for a local request
    size_t len = uapi_end(p->op, p->used);
    BOOL ok;
    if (!len) {
        p->phase = READ_OP;
        ok = ReadFile(p->h, p->op + p->used, sizeof p->op - p->used, NULL, &p->io);
    } else {
        int kind = uapi_kind(p->op, len);
        p->reply.len = 0;
        if (kind == UAPI_GET) {
            // The Windows device clock counts from boot. UAPI timestamps use Unix time.
            struct timespec wall;
            timespec_get(&wall, TIME_UTC);
            uint64_t epoch = (uint64_t)wall.tv_sec * 1000000000ULL + wall.tv_nsec - now;
            status_get(&p->reply, port, k->dev, k->npeers, k->aips, k->ptx, k->prx, epoch);
        } else { // on the thread that owns the data path, between packets
            peer_edit e;
            int err = kind == UAPI_SET ? edit_parse(k, p->op + 6, &e) : EINVAL;
            if (!err) err = edit_peer(k, &e);
            axis_wipe(&e, sizeof e);
            emit(&p->reply, "errno=%d\n\n", err);
        }
        memmove(p->op, p->op + len, p->used -= (DWORD)len);
        axis_wipe(p->op + p->used, len);
        if (p->reply.len >= STATUS_CAP) return status_listen(p);
        p->phase = WRITE_OP;
        ok = WriteFile(p->h, p->reply.buf, (DWORD)p->reply.len, NULL, &p->io);
    }
    if (ok) SetEvent(p->io.hEvent);
    else if (GetLastError() != ERROR_IO_PENDING) status_listen(p);
}

static int show(const char *name) {
    char path[MAX_PATH];
    if (!*name || strlen(name) >= 128 || strpbrk(name, "/\\")) {
        fprintf(stderr, "axis: use the tunnel name without its directory or .conf extension\n");
        return 2;
    }
    snprintf(path, sizeof path, PIPE_BASE "%s", name);
    HANDLE h;
    for (int attempt = 0; ; attempt++) {
        h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                        SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
        if (h != INVALID_HANDLE_VALUE || attempt || GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeA(path, 1500)) break;
    }
    DWORD n;
    if (h == INVALID_HANDLE_VALUE || !WriteFile(h, "get=1\n\n", 7, &n, NULL) || n != 7) {
        fprintf(stderr, "axis: cannot query %s. Check the tunnel name, service and administrator rights.\n", name);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        return 1;
    }
    int fd = _open_osfhandle((intptr_t)h, _O_RDONLY | _O_BINARY);
    FILE *in = fd >= 0 ? _fdopen(fd, "rb") : NULL;
    if (!in) { if (fd >= 0) _close(fd); else CloseHandle(h); return 1; }
    int rc = status_print(name, in);
    fclose(in);
    return rc;
}
