// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Local kernel-to-kernel test. The receiver owns no route onward (TTL 1).
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/ip.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int stats(const char *name, struct if_data *out) {
    struct ifaddrs *list;
    if (getifaddrs(&list)) return -1;
    int found = -1;
    for (struct ifaddrs *p = list; p; p = p->ifa_next) {
        if (!p->ifa_addr || !p->ifa_data || p->ifa_addr->sa_family != AF_LINK || strcmp(name, p->ifa_name)) continue;
        *out = *(struct if_data *)p->ifa_data;
        found = 0;
        break;
    }
    freeifaddrs(list);
    return found;
}

int main(int argc, char **argv) {
    struct if_data before, after;
    if (argc != 3 || stats(argv[2], &before)) return 1;
    unsigned index = if_nametoindex(argv[1]);
    int fd = socket(AF_INET, SOCK_DGRAM, 0), ttl = 1;
    struct sockaddr_in dst = {.sin_len = sizeof dst, .sin_family = AF_INET, .sin_port = htons(55555)};
    if (!index || inet_pton(AF_INET, "192.0.2.2", &dst.sin_addr) != 1 ||
        setsockopt(fd, IPPROTO_IP, IP_BOUND_IF, &index, sizeof index) ||
        setsockopt(fd, IPPROTO_IP, IP_TTL, &ttl, sizeof ttl)) return 1;
    unsigned char payload[IP_MAXPACKET] = {0};
    // Pace the sweep to distinguish a size-dependent drop from queue pressure.
    unsigned count = 0;
    for (unsigned len = 28; len <= before.ifi_mtu && len <= sizeof payload; len++) {
        if (sendto(fd, payload, len - 28, 0, (struct sockaddr *)&dst, sizeof dst) != len - 28) return 1;
        count++;
        usleep(2000);
    }
    close(fd);
    sleep(1);
    if (stats(argv[2], &after)) return 1;
    unsigned received = after.ifi_ipackets - before.ifi_ipackets;
    printf("IPv4 lengths 28..%u: %u sent, %u handed to ifnet\n", before.ifi_mtu, count, received);
    return !count || received != count;
}
