// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Which data path a standalone profile selects, and why (D016). A typical network must stay on
// the kernel path. A known kernel gap must still report its reason: when a gap closes, this test
// fails until the gap leaves D016 and this file.
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <sys/socket.h>
#include "../tools/conf.h"

static int failed;

static void expect(const char *name, const char *const *aips, int n, int want) {
    static conf cf;
    memset(&cf, 0, sizeof cf);
    cf.kernel = PATH_AUTO, cf.npeers = n;
    for (int i = 0; i < n; i++) snprintf(cf.peer[i].aips, sizeof cf.peer[i].aips, "%s", aips[i]);
    select_path_mode(&cf);
    const char *got = cf.kernel == PATH_AUTO ? "kernel" : user_reason_name[cf.why];
    const char *exp = want < 0 ? "kernel" : user_reason_name[want];
    if (strcmp(got, exp)) {
        fprintf(stderr, "test_path: %s selects %s, expected %s%s\n", name, got, exp,
                want < 0 ? "" : " (gap closed? remove it from D016 and this test)");
        failed = 1;
    }
}

int main(void) {
    // Typical networks: the kernel path.
    expect("two members", (const char *[]){"10.0.0.2/32"}, 1, -1);
    expect("three members", (const char *[]){"10.0.0.2/32", "10.0.0.3/32"}, 2, -1);
    expect("site-to-site", (const char *[]){"10.0.0.2/32, 192.168.2.0/24", "10.0.0.3/32, 192.168.3.0/24"}, 2, -1);
    expect("one exit, two members", (const char *[]){"0.0.0.0/0"}, 1, -1);
    expect("exit among three", (const char *[]){"10.0.0.2/32", "0.0.0.0/0"}, 2, -1);
    expect("duplicate prefix: the later peer", (const char *[]){"10.0.0.2/32", "10.0.0.2/32"}, 2, -1);
    expect("exit among four", (const char *[]){"10.0.0.2/32", "10.0.0.3/32", "0.0.0.0/1, 128.0.0.0/1, 10.0.0.4/32"}, 3, -1);
    expect("both families", (const char *[]){"10.0.0.2/32, fd00::2/128", "0.0.0.0/0, ::/0"}, 2, -1);
    // Known kernel gaps (D016).
    char many[512] = "";
    for (int i = 0; i <= AXIS_KIF_AIPS; i++) snprintf(many + strlen(many), sizeof many - strlen(many), "%sfd00::%x/128", i ? "," : "", i + 1);
    expect("more prefixes than a message holds", (const char *[]){many}, 1, USER_PREFIX_LIMIT);
    // An explicit choice is never changed.
    static conf cf;
    cf.kernel = PATH_KERNEL, cf.npeers = 2;
    strcpy(cf.peer[0].aips, "10.0.0.2/32"), strcpy(cf.peer[1].aips, "0.0.0.0/0");
    select_path_mode(&cf);
    if (cf.kernel != PATH_KERNEL) fprintf(stderr, "test_path: DataPath = kernel was left\n"), failed = 1;
    if (!failed) puts("test_path: ok");
    return failed;
}
