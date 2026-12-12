// axis-ntctl: configures the AXIS Windows driver over IOCTL (D010 step 2 test tool, as axis-kctl on Linux).
//   axis-ntctl port PORT
//   axis-ntctl peer TXKEY RXKEY LOCAL_INDEX REMOTE_INDEX ENDPOINT_IP:PORT ALLOWED_IP/CIDR[,...]
//   axis-ntctl show
//   axis-ntctl prof   # ns per packet by stage since the last prof
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../axis_ioctl.h"
#pragma comment(lib, "ws2_32.lib")

static int hex(const char *s, unsigned char *o) {
    if (strlen(s) != 64) return -1;
    for (int i = 0; i < 32; i++) if (sscanf_s(s + 2 * i, "%2hhx", &o[i]) != 1) return -1;
    return 0;
}
static int die(const char *m) { fprintf(stderr, "axis-ntctl: %s\n", m); return 1; }

int main(int argc, char **argv) {
    if (argc < 2) return die("usage: port PORT | peer TX RX LIDX RIDX IP:PORT CIDR[,...] | show");
    HANDLE h = CreateFileW(AXIS_IOC_DEVICE, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return die("cannot open \\\\.\\AxisCtl (driver loaded? administrator?)");
    DWORD got = 0;
    BOOL ok;
    if (!strcmp(argv[1], "port") && argc == 3) {
        AXIS_IOC_PORT_IN in = { (unsigned short)atoi(argv[2]) };
        ok = DeviceIoControl(h, AXIS_IOC_SET_PORT, &in, sizeof in, NULL, 0, &got, NULL);
    } else if (!strcmp(argv[1], "peer") && argc == 8) {
        AXIS_IOC_PEER_IN in = { 0 };
        char ep[64], aips[512], *ctx = NULL;
        if (hex(argv[2], in.TxKey) || hex(argv[3], in.RxKey)) return die("keys: 64 hex digits");
        in.LocalIndex = strtoul(argv[4], NULL, 0), in.RemoteIndex = strtoul(argv[5], NULL, 0);
        strncpy_s(ep, sizeof ep, argv[6], _TRUNCATE);
        char *c = strrchr(ep, ':');
        if (!c) return die("endpoint: IP:PORT");
        *c = 0;
        if (inet_pton(AF_INET, ep, &in.EpAddr) != 1) return die("endpoint: IP:PORT");
        in.EpPort = htons((unsigned short)atoi(c + 1));
        strncpy_s(aips, sizeof aips, argv[7], _TRUNCATE);
        for (char *t = strtok_s(aips, ",", &ctx); t && in.NAip < AXIS_IOC_AIPS; t = strtok_s(NULL, ",", &ctx)) {
            char *sl = strchr(t, '/');
            in.Aip[in.NAip].Cidr = sl ? (*sl = 0, atoi(sl + 1)) : 32;
            if (inet_pton(AF_INET, t, &in.Aip[in.NAip].Addr) != 1) return die("allowed IP: A.B.C.D/N");
            in.NAip++;
        }
        ok = DeviceIoControl(h, AXIS_IOC_SET_PEER, &in, sizeof in, NULL, 0, &got, NULL);
        SecureZeroMemory(&in, sizeof in);
    } else if (!strcmp(argv[1], "show")) {
        AXIS_IOC_STATS_OUT o = { 0 };
        ok = DeviceIoControl(h, AXIS_IOC_GET_STATS, NULL, 0, &o, sizeof o, &got, NULL);
        if (ok) {
            char a[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &o.EpAddr, a, sizeof a);
            printf("listen_port=%u\nendpoint=%s:%u\ntx_packets=%llu tx_bytes=%llu tx_drops=%llu\n"
                   "rx_packets=%llu rx_bytes=%llu rx_drops=%llu rx_auth_fail=%llu rx_other=%llu rx_coalesced=%llu\n",
                   o.Port, a, ntohs(o.EpPort), o.TxPackets, o.TxBytes, o.TxDrops, o.RxPackets, o.RxBytes, o.RxDrops,
                   o.RxAuthFail, o.RxOther, o.RxCoalesced);
        }
    } else if (!strcmp(argv[1], "prof")) { // per-stage cost since the last "prof"
        static const char *name[AXIS_P_N] = { "rx copy", "rx open", "rx queue", "rx reseq", "rx build", "rx indicate",
                                              "tx copy", "tx seal", "tx submit" };
        AXIS_IOC_PROF_OUT o = { 0 };
        ok = DeviceIoControl(h, AXIS_IOC_GET_PROF, NULL, 0, &o, sizeof o, &got, NULL);
        for (int i = 0; ok && i < AXIS_P_N; i++)
            if (o.Packets[i])
                printf("%-12s %8.0f ns/packet  %6.1f packets/call  %12llu packets\n", name[i],
                       (double)o.Ticks[i] * 1e9 / (double)o.Freq / (double)o.Packets[i], (double)o.Packets[i] / (double)o.Calls[i],
                       o.Packets[i]);
    } else return die("unknown command");
    if (!ok) { fprintf(stderr, "axis-ntctl: error %lu\n", GetLastError()); return 1; }
    return 0;
}
