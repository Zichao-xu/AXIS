// Numeric endpoints must survive config -> dual-stack socket -> driver -> status.
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../tools/conf.h"
#include "kprefix.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "KIF check failed at line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    const char *cases[] = { "192.0.2.1:1", "[2001:db8::1]:65535", "[::1]:1234", "[::ffff:192.0.2.1]:1" };
    (void)load_conf;
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        struct sockaddr_in6 sa;
        axis_kif_ep ep, parsed = { 0 };
        struct in6_addr addr;
        char buf[64], text[64];
        CHECK(!resolve(cases[i], &sa));
        axis_ep_pack(&ep, &sa.sin6_addr, sa.sin6_port);
        axis_ep_unpack(&addr, &ep);
        CHECK(!memcmp(&addr, &sa.sin6_addr, sizeof addr));
        km_ep_str(&ep, buf, sizeof buf);
        CHECK(!strcmp(buf, cases[i == 3 ? 0 : i]));
        strcpy(text, buf);
        CHECK(!km_endpoint(text, &parsed) && !memcmp(&parsed, &ep, sizeof ep));
    }
    axis_kif_prefix x;
    CHECK(!km_prefix("2001:db8::/65", &x) && x.family == 6 && x.cidr == 65);
    CHECK(km_prefix("::/129", &x) && km_prefix("192.0.2.1/33", &x));
    struct sockaddr_in6 sa;
    CHECK(resolve("[::1]x:1", &sa) && resolve("[::1]:", &sa) && resolve("::1:1", &sa));
    puts("kernel endpoints: all passed");
    return 0;
}
