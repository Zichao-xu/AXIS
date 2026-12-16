// Linux opt-in, local administrator only. Mesh owns OS routes (Table=off).
// Each request names one peer. An existing peer retains its keys and paths
// on prefix replacement. A removed peer loses all key slots.
#pragma once

static int live_table(tun_ctx *c, int index, const char *replacement, axis_aip *next) {
    for (int i = 0; i < 16; i++) {
        const char *text = i == index ? replacement : c->aips[i];
        if (!text) continue;
        char buf[512], *save;
        if (!*text || strlen(text) >= sizeof buf) return EINVAL;
        strcpy(buf, text);
        int n = 0;
        for (char *s = strtok_r(buf, ", ", &save); s; s = strtok_r(NULL, ", ", &save)) {
            size_t prev = next->n;
            if (++n > AXIS_KIF_AIPS || strlen(s) >= 64 || !strchr(s, '/') ||
                axis_aip_add(next, s, &c->dev.peers[i]) || prev == next->n) return EINVAL;
        }
        if (!n) return EINVAL;
    }
    // Never let a withdrawal expose a more specific route to another owner.
    for (size_t i = 0; i < next->n; i++) {
        axis_aip_entry *a = &next->e[i];
        if (!a->bits) return EINVAL;
        for (size_t j = i + 1; j < next->n; j++) {
            axis_aip_entry *b = &next->e[j]; // sorted longest first
            unsigned bytes = b->bits / 8, bits = b->bits % 8;
            if (a->v6 == b->v6 && !memcmp(a->addr, b->addr, bytes) &&
                (!bits || !((a->addr[bytes] ^ b->addr[bytes]) >> (8 - bits)))) return EEXIST;
        }
    }
    return 0;
}

static int live_edit(tun_ctx *c, const uint8_t pub[32], axis_endpoint *ep, char *text, const uint8_t *psk) {
    int i, added = 0, err = EINVAL;
    axis_aip next = {0};
    km *k = c->manager;
    char *copy = text ? strdup(text) : NULL;
    if (text && !copy) return ENOMEM;
    for (i = 0; i < c->npeers; i++)
        if (c->aips[i] && !memcmp(c->dev.peers[i].hs.pub, pub, 32)) break;
    if (i == c->npeers) {
        if (!text) return ENOENT;
        axis_dpeer *p = axis_device_add_peer(&c->dev, pub, psk, ep);
        if (!p) goto done;
        i = (int)(p - c->dev.peers);
        added = 1;
    } else if (ep || psk) goto done; // never replace authenticated paths via a prefix edit
    err = live_table(c, i, text, &next);
    if (err) goto done;
    if (k) {
        axis_kif_peer pe = { .peer = (uint32_t)i };
        if (text) {
            char buf[512], *save;
            strcpy(buf, text);
            for (char *s = strtok_r(buf, ",", &save); s; s = strtok_r(NULL, ",", &save))
                if (km_prefix(s, &pe.aip[pe.naip++])) { err = EINVAL; goto done; }
            if (!added) pe.ep[0] = k->peers[i].ep[0];
            else if (ep && km_ep_of(&pe.ep[0], ep)) { err = EINVAL; goto done; }
        }
        err = -k->cmd(k, AXIS_KIF_EDIT_PEER, &pe, sizeof pe, NULL, 0);
        if (err) goto done;
        k->peers[i] = pe;
        if (!text) {
            memset(k->keys[i], 0, sizeof k->keys[i]);
            k->tx[i] = 0;
            k->rx_data[i] = k->tx_pk[i] = k->nokey[i] = 0;
        }
    }
    if (!text) {
        // All reference jobs drained before taking smu. No key can be held.
        if (axis_device_remove_peer(&c->dev, i)) { g_stop = 1; err = EBUSY; goto done; }
        free((void *)c->host[i]);
        c->host[i] = NULL;
        c->ptx[i] = c->prx[i] = c->switches[i] = c->resolved_ns[i] = 0;
    }
    axis_aip_free(&c->aip);
    c->aip = next;
    free(c->aips[i]);
    c->aips[i] = copy;
    c->npeers = (int)c->dev.npeers;
    if (k) k->npeers = c->npeers;
    return 0;
done:
    if (added) axis_device_remove_peer(&c->dev, i);
    axis_aip_free(&next);
    free(copy);
    return err;
}

static int live_request(tun_ctx *c, FILE *in) {
    struct ucred cred;
    socklen_t len = sizeof cred;
    if (getsockopt(fileno(in), SOL_SOCKET, SO_PEERCRED, &cred, &len) || cred.uid) return EPERM;
    char line[704], *host, *text;
    uint8_t pub[32];
    if (!fgets(line, sizeof line, in) || !strchr(line, '\n') || fgetc(in) != '\n') return EINVAL;
    line[strcspn(line, "\n")] = 0;
    if (!(host = strchr(line, ' ')) || host - line != 64 || parse_hex(line, pub, 32)) return EINVAL;
    if (!(text = strchr(++host, ' '))) return EINVAL;
    *text++ = 0;
    if (!*text || strlen(text) >= 512 || strpbrk(text, " \t\r") || *text == ',' ||
        text[strlen(text)-1] == ',' || strstr(text, ",,")) return EINVAL;
    axis_endpoint ep, *endpoint = NULL;
    if (strcmp(host, "-")) {
        axis_kif_ep numeric = {0};
        if (km_endpoint(host, &numeric)) return EINVAL;
        km_ep_from(&ep, &numeric);
        endpoint = &ep;
    }
    uint8_t secret[32] = {0}, *psk = NULL;
#ifdef AXIS_MANAGED_PQ
    // Mesh always adds a fresh peer with a provisioned, nonzero key.
    // Removal is the only operation permitted without one.
    if (strcmp(text, "-")) {
        char *field = strchr(text, ':');
        if (!field || strlen(field + 1) != 64) return EINVAL;
        *field++ = 0;
        int bad = parse_hex(field, secret, sizeof secret);
        axis_wipe(field, 64);
        if (bad || !axis_ct_compare(secret, (uint8_t[32]){0}, 32)) {
            axis_wipe(secret, sizeof secret);
            return EINVAL;
        }
        psk = secret;
    }
#endif
    pthread_rwlock_wrlock(&c->membership);
    pthread_mutex_lock(&c->smu);
    int err = live_edit(c, pub, endpoint, strcmp(text, "-") ? text : NULL, psk);
    axis_wipe(secret, sizeof secret);
    pthread_mutex_unlock(&c->smu);
    pthread_rwlock_unlock(&c->membership);
    return err;
}
