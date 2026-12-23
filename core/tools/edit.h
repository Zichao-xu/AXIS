// WireGuard's UAPI "set" (wireguard.com/xplatform) for one peer, the same on every platform and
// data path: public_key, then remove=true, or preshared_key, endpoint (an address, never a name),
// replace_allowed_ips=true and allowed_ip. It is served where the profile lists no peers: those
// belong to the controller that holds our standard input. A listed peer belongs to the file.
// The caller stops the data path and holds the device lock around edit_peer.
#pragma once
#include <errno.h>
typedef struct {
    uint8_t pub[32], psk[32];
    int has_pub, has_psk, has_ep, remove, replace;
    axis_endpoint ep;
    char aips[512];
} peer_edit;

static int edit_key(const char *v, uint8_t out[32]) { return strlen(v) != 64 || parse_hex(v, out, 32); }

static int edit_parse(const km *k, char *op, peer_edit *e) { // the lines after "set=1"
    char *save;
    memset(e, 0, sizeof *e);
    if (!k->controlled) return EOPNOTSUPP;
    for (char *l = strtok_r(op, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        char *v = strchr(l, '=');
        struct sockaddr_in6 sa;
        if (!v) return EINVAL;
        *v++ = 0;
        if (!strcmp(l, "public_key")) { if (e->has_pub++ || edit_key(v, e->pub)) return EINVAL; }
        else if (!e->has_pub) return EINVAL;
        else if (!strcmp(l, "preshared_key")) { if (e->has_psk++ || edit_key(v, e->psk)) return EINVAL; }
        else if (!strcmp(l, "endpoint")) {
            if (e->has_ep++ || resolve(v, &sa, AI_NUMERICHOST | AI_NUMERICSERV) || !sa.sin6_port) return EINVAL;
            e->ep.len = sizeof sa, memcpy(e->ep.b, &sa, sizeof sa);
        } else if (!strcmp(l, "allowed_ip")) {
            if (strpbrk(v, ", ") || strlen(e->aips) + strlen(v) + 2 > sizeof e->aips) return EINVAL;
            append(e->aips, sizeof e->aips, v);
        } else if (strcmp(v, "true")) return EINVAL;
        else if (!strcmp(l, "remove")) e->remove = 1;
        else if (!strcmp(l, "replace_allowed_ips")) e->replace = 1;
        else return EINVAL;
    }
    return e->has_pub ? 0 : EINVAL;
}

// The whole table with peer `index` changed to `replacement`, or without it (NULL).
static int edit_table(km *k, int index, const char *replacement, axis_aip *next) {
    for (int i = 0; i < TUN_PEERS; i++) {
        const char *text = i == index ? replacement : k->aips[i];
        if (!text) continue;
        char buf[512], *save;
        snprintf(buf, sizeof buf, "%s", text);
        int n = 0;
        for (char *s = strtok_r(buf, ",", &save); s; s = strtok_r(NULL, ",", &save)) {
            size_t prev = next->n;
            if (++n > AXIS_KIF_AIPS || strlen(s) >= 64 || !strchr(s, '/') ||
                axis_aip_add(next, s, &k->dev->peers[i]) || prev == next->n) return EINVAL;
        }
        if (!n) return EINVAL;
    }
    // Only an exit's two IPv4 halves may contain other prefixes: longest match decides (spec §7.6).
    // Any other overlap could let a withdrawal hand a more specific route to another owner.
    for (size_t i = 0; i < next->n; i++) {
        if (!next->e[i].bits) return EINVAL;
        for (size_t j = i + 1; j < next->n; j++) {
            axis_aip_entry *b = &next->e[j]; // sorted longest first
            if (!b->v6 && b->bits == 1) continue;
            if (prefix_overlap(&next->e[i], b)) return EEXIST;
        }
    }
    return 0;
}

// An existing peer keeps its paths, and its key unless a new one is given. A removed peer
// loses every key before its slot can be reused.
static int edit_peer(km *k, const peer_edit *e) {
    int i = 0, err = EINVAL;
    axis_aip next = {0};
    char *copy = NULL;
    while (i < k->npeers && (!k->aips[i] || memcmp(k->dev->peers[i].hs.pub, e->pub, 32))) i++;
    int found = i < k->npeers;
    if (e->remove && !found) return 0;
    if (e->remove ? e->has_psk || e->has_ep || *e->aips : found ? !e->replace || e->has_ep : !e->has_psk) return EINVAL;
    // The kernel path carries IPv4 so far. Refuse the rest aloud: such a peer would never send (D016).
    if (k->cmd && (strchr(e->aips, ':') || (e->has_ep && !IN6_IS_ADDR_V4MAPPED(&((const struct sockaddr_in6 *)(const void *)e->ep.b)->sin6_addr))))
        return EAFNOSUPPORT;
    if (!e->remove && !(copy = strdup(e->aips))) return ENOMEM;
    if (!e->remove && !found) {
        axis_dpeer *p = axis_device_add_peer(k->dev, e->pub, e->psk, e->has_ep ? &e->ep : NULL);
        if (!p) goto undo; // no free slot, or a key that is missing, ours or already used
        i = (int)(p - k->dev->peers);
    }
    if ((err = edit_table(k, i, copy, &next))) goto undo;
    err = EINVAL;
    if (found && e->has_psk && !axis_device_configure(k->dev, e->pub, e->psk, NULL, 1)) goto undo;
    if (e->remove) {
        if (axis_device_remove_peer(k->dev, i)) { // a stopped data path holds no key
            fprintf(stderr, "axis-tun: a removed peer's key is still in use\n");
            exit(1);
        }
        k->ptx[i] = k->prx[i] = 0;
    }
    axis_aip_free(k->aip);
    *k->aip = next;
    free(k->aips[i]);
    k->aips[i] = copy;
    k->npeers = (int)k->dev->npeers;
    if (!k->cmd) return 0;
    // Publish routes now. The no-key counter starts a handshake on demand.
    if (found) memset(&k->ep[i], 0, sizeof k->ep[i]);
    km_sync(k, i, now_ns());
    if (e->remove) {
        axis_kif_peer empty = { .peer = (uint32_t)i };
        if (k->cmd(k, AXIS_KIF_SET_PEER, &empty, sizeof empty, NULL, 0)) k->failed = 1;
    }
    return k->failed ? EIO : 0;
undo:
    if (!found) axis_device_remove_peer(k->dev, i);
    axis_aip_free(&next);
    free(copy);
    return err;
}
