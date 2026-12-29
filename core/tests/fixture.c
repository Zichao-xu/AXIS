// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Standalone network tests only. No profile or test-key reader in the engine binary.
#include "../tools/axis.c"

static void hex(FILE *f, const uint8_t key[32]) {
    for (int i = 0; i < 32; i++) fprintf(f, "%02x", key[i]);
    fputc('\n', f);
}

// A disposable star with one or two edges. Each pair has its own random secret.
static int generate(const char *dir) {
    uint8_t seed[32], pub[3][32], secret[32];
    if (chdir(dir)) return 1;
    umask(077);
    for (int i = 0; i < 3; i++) {
        char name[] = "node1";
        name[4] += i;
        if (axis_randombytes(seed, sizeof seed)) return 1;
        axis_node_id(pub[i], seed);
        FILE *f = fopen(name, "wx");
        if (!f) return 1;
        hex(f, seed);
        axis_wipe(seed, sizeof seed);
        if (ferror(f) || fclose(f)) return 1;
    }
    for (int i = 1; i < 3; i++) {
        if (axis_randombytes(secret, sizeof secret)) return 1;
        for (int j = 0; j < 2; j++) {
            char name[] = "peer11";
            name[4 + j] += i;
            FILE *f = fopen(name, "wx");
            if (!f) return 1;
            hex(f, pub[j ? i : 0]);
            hex(f, secret);
            if (ferror(f) || fclose(f)) return 1;
        }
        axis_wipe(secret, sizeof secret);
    }
    return 0;
}

static int fixture(const char *path, conf *cf) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[BUFSIZ];
    peer_cfg *p = NULL;
    int ok = 0;
    conf_init(cf);
    if (!fgets(line, sizeof line, f) || parse_key(trim(line), cf->priv)) goto done;
    cf->has_priv = 1;
    while (fgets(line, sizeof line, f)) {
        char *k = trim(line), *v = strchr(k, '=');
        if (!strcmp(k, "[Peer]")) {
            if (cf->npeers == CONF_PEERS) goto done;
            p = &cf->peer[cf->npeers++];
            if (!fgets(line, sizeof line, f) || parse_key(trim(line), p->pub) ||
                !fgets(line, sizeof line, f) || parse_key(trim(line), p->psk)) goto done;
            p->has_psk = 1;
            continue;
        }
        if (!v) goto done;
        *v++ = 0;
        k = trim(k);
        v = trim(v);
        if (!p) {
            if (interface_field(cf, k, v)) goto done;
        } else if (!strcmp(k, "Endpoint")) snprintf(p->eps, sizeof p->eps, "%s", v);
        else if (!strcmp(k, "AllowedIPs")) snprintf(p->aips, sizeof p->aips, "%s", v);
        else if (!strcmp(k, "PersistentKeepalive")) p->keepalive = atoi(v);
        else goto done;
    }
    ok = !ferror(f) && cf->npeers;
done:
    fclose(f);
    axis_wipe(line, sizeof line);
    if (!ok) axis_wipe(cf, sizeof *cf);
    return ok ? 0 : -1;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "generate")) return generate(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "check")) {
        conf cf;
        int result = fixture(argv[2], &cf);
        axis_wipe(&cf, sizeof cf);
        return result != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "controller")) {
        conf cf;
        int result = controller_conf("-", &cf);
        axis_wipe(&cf, sizeof cf);
        return result != 0;
    }
    return axis_engine(argc, argv, fixture);
}
