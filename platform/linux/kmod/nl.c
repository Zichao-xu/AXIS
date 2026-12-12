// SPDX-License-Identifier: MIT OR GPL-2.0
// Control interface of the AXIS Linux kernel data path over generic netlink (D011). Root only.
#include <net/genetlink.h>
#include <net/sock.h>
#include "axis_k.h"

static const struct nla_policy axis_policy[AXIS_A_MAX + 1] = {
    [AXIS_A_IFINDEX] = { .type = NLA_U32 },
    [AXIS_A_MSG] = { .type = NLA_BINARY, .len = sizeof(axis_kif_send) },
};

static struct genl_family axis_family;

static struct axis_kdev *dev_of(struct genl_info *info) { // under RTNL
    if (!info->attrs[AXIS_A_IFINDEX]) return NULL;
    return axis_kdev_get(genl_info_net(info), nla_get_u32(info->attrs[AXIS_A_IFINDEX]));
}

static void *msg_of(struct genl_info *info, size_t need) {
    struct nlattr *a = info->attrs[AXIS_A_MSG];
    return a && nla_len(a) >= (int)need ? nla_data(a) : NULL;
}

static int set_dev(struct sk_buff *skb, struct genl_info *info) {
    axis_kif_dev *m = msg_of(info, sizeof(*m));
    struct axis_kdev *ad;
    int err = -ENODEV;
    if (!m) return -EINVAL;
    rtnl_lock();
    ad = dev_of(info);
    if (ad) {
        err = m->port ? axis_kdev_bind(ad, m->port) : 0;
        if (!err) WRITE_ONCE(ad->listener, info->snd_portid); // events go to the caller
    }
    rtnl_unlock();
    return err;
}

static int set_peer(struct sk_buff *skb, struct genl_info *info) {
    axis_kif_peer *m = msg_of(info, sizeof(*m));
    struct axis_kdev *ad;
    struct axis_peer *p;
    int err = -ENODEV, n = 0;
    if (!m || m->peer >= AXIS_KPEERS || m->naip > AXIS_KIF_AIPS) return -EINVAL;
    rtnl_lock();
    ad = dev_of(info);
    if (!ad) goto out;
    p = &ad->peer[m->peer];
    WRITE_ONCE(p->naip, 0);
    synchronize_net();
    for (u32 i = 0; i < m->naip; i++) {
        if (m->aip[i].family != 4 || m->aip[i].cidr > 32) continue; // IPv4 in this phase
        memcpy(&p->aip[n].addr, m->aip[i].addr, 4);
        p->aip[n++].cidr = (u8)m->aip[i].cidr;
    }
    WRITE_ONCE(p->naip, n);
    if (m->ep[0].family == 4) {
        __be32 a;
        memcpy(&a, m->ep[0].addr, 4);
        WRITE_ONCE(p->ep_addr, a);
        WRITE_ONCE(p->ep_port, m->ep[0].port);
        dst_cache_reset(&p->dst);
    }
    err = 0;
out:
    rtnl_unlock();
    return err;
}

static int add_key(struct sk_buff *skb, struct genl_info *info) {
    axis_kif_key *m = msg_of(info, sizeof(*m));
    struct axis_kdev *ad;
    struct axis_peer *p;
    struct axis_kp *k, *old = NULL;
    int err = -ENODEV, j, slot = -1;
    if (!m || m->peer >= AXIS_KPEERS) return -EINVAL;
    k = axis_kp_new(m->tx, m->rx, m->local_index, m->remote_index, 0);
    memzero_explicit(m->tx, sizeof m->tx), memzero_explicit(m->rx, sizeof m->rx);
    if (!k) return -ENOMEM;
    rtnl_lock();
    ad = dev_of(info);
    if (!ad) goto out;
    p = &ad->peer[m->peer];
    for (j = 0; j < AXIS_KKEYS && slot < 0; j++) // a free slot, else one that is not sending
        if (!rcu_access_pointer(p->key[j])) slot = j;
    for (j = 0; j < AXIS_KKEYS && slot < 0; j++)
        if (rcu_access_pointer(p->key[j]) != rcu_access_pointer(p->tx)) slot = j;
    old = rcu_dereference_protected(p->key[slot], lockdep_rtnl_is_held());
    rcu_assign_pointer(p->key[slot], k);
    k = NULL, err = 0;
out:
    rtnl_unlock();
    axis_kp_put(old);
    axis_kp_put(k);
    return err;
}

static int set_tx(struct sk_buff *skb, struct genl_info *info) {
    axis_kif_txkey *m = msg_of(info, sizeof(*m));
    struct axis_kdev *ad;
    struct axis_kp *k;
    int err = -ENODEV;
    if (!m || m->peer >= AXIS_KPEERS) return -EINVAL;
    rtnl_lock();
    ad = dev_of(info);
    if (ad && !m->local_index) { // no send key: data waits for a handshake (counted as tx_nokey)
        RCU_INIT_POINTER(ad->peer[m->peer].tx, NULL);
        err = 0;
    } else if (ad) {
        k = axis_kp_find(&ad->peer[m->peer], m->local_index);
        err = k ? 0 : -ENOENT;
        if (k) rcu_assign_pointer(ad->peer[m->peer].tx, k);
    }
    rtnl_unlock();
    return err;
}

static int del_key(struct sk_buff *skb, struct genl_info *info) {
    axis_kif_txkey *m = msg_of(info, sizeof(*m));
    struct axis_kdev *ad;
    struct axis_kp *gone = NULL;
    int err = -ENODEV;
    if (!m) return -EINVAL;
    rtnl_lock();
    ad = dev_of(info);
    for (int i = 0; ad && i < AXIS_KPEERS && !gone; i++) {
        struct axis_peer *p = &ad->peer[i];
        for (int j = 0; j < AXIS_KKEYS && !gone; j++) {
            struct axis_kp *k = rcu_dereference_protected(p->key[j], lockdep_rtnl_is_held());
            if (!k || k->kp.local_index != m->local_index) continue;
            if (rcu_access_pointer(p->tx) == k) RCU_INIT_POINTER(p->tx, NULL);
            RCU_INIT_POINTER(p->key[j], NULL);
            gone = k;
        }
    }
    if (ad) err = gone ? 0 : -ENOENT;
    rtnl_unlock();
    axis_kp_put(gone);
    return err;
}

static int send_raw(struct sk_buff *skb, struct genl_info *info) {
    axis_kif_send *m = msg_of(info, offsetof(axis_kif_send, data));
    struct axis_kdev *ad;
    __be32 a;
    int err = -ENODEV;
    if (!m || m->to.family != 4 || m->len > AXIS_KIF_DATA_MAX ||
        nla_len(info->attrs[AXIS_A_MSG]) < (int)(offsetof(axis_kif_send, data) + m->len))
        return -EINVAL;
    memcpy(&a, m->to.addr, 4);
    rtnl_lock();
    ad = dev_of(info);
    if (ad) err = axis_kdev_send(ad, a, m->to.port, m->data, m->len);
    rtnl_unlock();
    return err;
}

static int get_peer(struct sk_buff *skb, struct genl_info *info) {
    axis_kif_txkey *m = msg_of(info, sizeof(*m)); // peer
    axis_kif_stats st = { 0 };
    struct axis_kdev *ad;
    struct sk_buff *msg;
    void *hdr;
    int err = -ENODEV;
    if (!m || m->peer >= AXIS_KPEERS) return -EINVAL;
    rtnl_lock();
    ad = dev_of(info);
    if (ad) {
        struct axis_peer *p = &ad->peer[m->peer];
        __be32 a = READ_ONCE(p->ep_addr);
        st.tx_packets = atomic64_read(&p->tx_packets), st.tx_bytes = atomic64_read(&p->tx_bytes);
        st.rx_packets = atomic64_read(&p->rx_packets), st.rx_bytes = atomic64_read(&p->rx_bytes);
        st.tx_nokey = atomic64_read(&p->tx_nokey), st.rx_data = atomic64_read(&p->rx_data);
        if (a) st.ep.family = 4, st.ep.port = READ_ONCE(p->ep_port), memcpy(st.ep.addr, &a, 4);
        err = 0;
    }
    rtnl_unlock();
    if (err) return err;
    msg = genlmsg_new(nla_total_size(sizeof st), GFP_KERNEL);
    if (!msg) return -ENOMEM;
    hdr = genlmsg_put_reply(msg, info, &axis_family, 0, AXIS_KIF_GET_PEER);
    if (!hdr || nla_put(msg, AXIS_A_MSG, sizeof st, &st)) {
        nlmsg_free(msg);
        return -EMSGSIZE;
    }
    genlmsg_end(msg, hdr);
    return genlmsg_reply(msg, info);
}

// An event for the service (softirq or process context). Dropped when nobody listens.
void axis_nl_event(struct axis_kdev *ad, u32 kind, u32 lidx, __be32 src, __be16 sport, const void *data, u32 len) {
    u32 portid = READ_ONCE(ad->listener);
    size_t sz = offsetof(axis_kif_event, data) + len;
    axis_kif_event *e;
    struct sk_buff *msg;
    struct nlattr *a;
    void *hdr;
    if (!portid || len > AXIS_KIF_DATA_MAX) return;
    msg = genlmsg_new(nla_total_size(sz), GFP_ATOMIC);
    if (!msg) return;
    hdr = genlmsg_put(msg, 0, 0, &axis_family, 0, AXIS_CMD_EVENT);
    a = hdr ? nla_reserve(msg, AXIS_A_MSG, sz) : NULL;
    if (!a) { nlmsg_free(msg); return; }
    e = nla_data(a);
    memset(e, 0, offsetof(axis_kif_event, data));
    e->kind = kind, e->local_index = lidx, e->len = len;
    e->from.family = 4, e->from.port = sport;
    memcpy(e->from.addr, &src, 4);
    if (len) memcpy(e->data, data, len);
    genlmsg_end(msg, hdr);
    genlmsg_unicast(dev_net(ad->dev), msg, portid);
}

static const struct genl_small_ops axis_ops[] = {
    { .cmd = AXIS_KIF_SET_DEV, .doit = set_dev, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_SET_PEER, .doit = set_peer, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_ADD_KEY, .doit = add_key, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_SET_TX, .doit = set_tx, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_DEL_KEY, .doit = del_key, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_SEND, .doit = send_raw, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_GET_PEER, .doit = get_peer, .flags = GENL_UNS_ADMIN_PERM },
};

static struct genl_family axis_family __ro_after_init = {
    .name = AXIS_GENL_NAME,
    .version = AXIS_GENL_VERSION,
    .maxattr = AXIS_A_MAX,
    .policy = axis_policy,
    .netnsok = true,
    .module = THIS_MODULE,
    .small_ops = axis_ops,
    .n_small_ops = ARRAY_SIZE(axis_ops),
    .resv_start_op = AXIS_CMD_EVENT + 1,
};

int axis_nl_init(void) { return genl_register_family(&axis_family); }
void axis_nl_exit(void) { genl_unregister_family(&axis_family); }
