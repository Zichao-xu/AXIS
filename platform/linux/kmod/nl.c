// SPDX-License-Identifier: MIT OR GPL-2.0
// Generic netlink configuration of the AXIS kernel data path (D009 phase 1). Root only.
#include <net/genetlink.h>
#include <net/sock.h>
#include "axis_k.h"

static const struct nla_policy axis_policy[AXIS_A_MAX + 1] = {
    [AXIS_A_IFINDEX] = { .type = NLA_U32 },
    [AXIS_A_PORT] = { .type = NLA_U16 },
    [AXIS_A_PEER] = NLA_POLICY_MAX(NLA_U32, AXIS_KPEERS - 1),
    [AXIS_A_TXKEY] = NLA_POLICY_EXACT_LEN(AXIS_KEY_LEN),
    [AXIS_A_RXKEY] = NLA_POLICY_EXACT_LEN(AXIS_KEY_LEN),
    [AXIS_A_LIDX] = { .type = NLA_U32 },
    [AXIS_A_RIDX] = { .type = NLA_U32 },
    [AXIS_A_EPADDR] = { .type = NLA_U32 },
    [AXIS_A_EPPORT] = { .type = NLA_U16 },
    [AXIS_A_AIPS] = { .type = NLA_BINARY, .len = AXIS_KAIPS * 8 },
};

static struct genl_family axis_family;

static struct axis_kdev *dev_of(struct genl_info *info) {
    if (!info->attrs[AXIS_A_IFINDEX]) return NULL;
    return axis_kdev_get(genl_info_net(info), nla_get_u32(info->attrs[AXIS_A_IFINDEX]));
}

static int set_dev(struct sk_buff *skb, struct genl_info *info) {
    struct axis_kdev *ad;
    int err = -ENODEV;
    rtnl_lock();
    ad = dev_of(info);
    if (ad && info->attrs[AXIS_A_PORT]) err = axis_kdev_bind(ad, nla_get_u16(info->attrs[AXIS_A_PORT]));
    rtnl_unlock();
    return err;
}

static int set_peer(struct sk_buff *skb, struct genl_info *info) {
    struct nlattr **a = info->attrs;
    struct axis_kdev *ad;
    struct axis_peer *p;
    struct axis_kp *k = NULL, *old;
    int err = -ENODEV;

    if (!a[AXIS_A_PEER]) return -EINVAL;
    if (a[AXIS_A_TXKEY] || a[AXIS_A_RXKEY]) {
        if (!a[AXIS_A_TXKEY] || !a[AXIS_A_RXKEY] || !a[AXIS_A_LIDX] || !a[AXIS_A_RIDX]) return -EINVAL;
        k = axis_kp_new(nla_data(a[AXIS_A_TXKEY]), nla_data(a[AXIS_A_RXKEY]), nla_get_u32(a[AXIS_A_LIDX]),
                        nla_get_u32(a[AXIS_A_RIDX]), 0);
        if (!k) return -ENOMEM;
    }
    rtnl_lock();
    ad = dev_of(info);
    if (!ad) goto out;
    p = &ad->peer[nla_get_u32(a[AXIS_A_PEER])];
    if (a[AXIS_A_EPADDR]) WRITE_ONCE(p->ep_addr, nla_get_be32(a[AXIS_A_EPADDR]));
    if (a[AXIS_A_EPPORT]) WRITE_ONCE(p->ep_port, nla_get_be16(a[AXIS_A_EPPORT]));
    if (a[AXIS_A_EPADDR] || a[AXIS_A_EPPORT]) dst_cache_reset(&p->dst);
    if (a[AXIS_A_AIPS]) {
        const __be32 *v = nla_data(a[AXIS_A_AIPS]);
        int n = nla_len(a[AXIS_A_AIPS]) / 8;
        WRITE_ONCE(p->naip, 0);
        synchronize_net();
        for (int i = 0; i < n; i++) {
            u32 cidr = ntohl(v[2 * i + 1]);
            if (cidr > 32) { err = -EINVAL; goto out; }
            p->aip[i].addr = v[2 * i], p->aip[i].cidr = (u8)cidr;
        }
        WRITE_ONCE(p->naip, n);
    }
    if (k) {
        old = rcu_dereference_protected(p->prev, lockdep_rtnl_is_held());
        rcu_assign_pointer(p->prev, rcu_dereference_protected(p->cur, lockdep_rtnl_is_held()));
        rcu_assign_pointer(p->cur, k);
        axis_kp_put(old);
        k = NULL;
    }
    err = 0;
out:
    rtnl_unlock();
    axis_kp_put(k);
    return err;
}

static int get_peer(struct sk_buff *skb, struct genl_info *info) {
    struct axis_kdev *ad;
    struct axis_peer *p;
    struct sk_buff *msg;
    void *hdr;
    int err = -ENODEV;

    if (!info->attrs[AXIS_A_PEER]) return -EINVAL;
    msg = genlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
    if (!msg) return -ENOMEM;
    rtnl_lock();
    ad = dev_of(info);
    if (!ad) goto fail;
    p = &ad->peer[nla_get_u32(info->attrs[AXIS_A_PEER])];
    hdr = genlmsg_put_reply(msg, info, &axis_family, 0, AXIS_CMD_GET_PEER);
    err = -EMSGSIZE;
    if (!hdr || nla_put_u64_64bit(msg, AXIS_A_TXBYTES, atomic64_read(&p->tx_bytes), AXIS_A_UNSPEC) ||
        nla_put_u64_64bit(msg, AXIS_A_RXBYTES, atomic64_read(&p->rx_bytes), AXIS_A_UNSPEC) ||
        nla_put_u64_64bit(msg, AXIS_A_RXOTHER, atomic64_read(&ad->rx_other), AXIS_A_UNSPEC) ||
        nla_put_u64_64bit(msg, AXIS_A_RXCTL, atomic64_read(&ad->rx_ctl), AXIS_A_UNSPEC) ||
        nla_put_be32(msg, AXIS_A_EPADDR, READ_ONCE(p->ep_addr)) || nla_put_be16(msg, AXIS_A_EPPORT, READ_ONCE(p->ep_port)))
        goto fail;
    rtnl_unlock();
    genlmsg_end(msg, hdr);
    return genlmsg_reply(msg, info);
fail:
    rtnl_unlock();
    nlmsg_free(msg);
    return err;
}

static const struct genl_small_ops axis_ops[] = {
    { .cmd = AXIS_CMD_SET_DEV, .doit = set_dev, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_CMD_SET_PEER, .doit = set_peer, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_CMD_GET_PEER, .doit = get_peer, .flags = GENL_UNS_ADMIN_PERM },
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
    .resv_start_op = __AXIS_CMD_MAX,
};

int axis_nl_init(void) { return genl_register_family(&axis_family); }
void axis_nl_exit(void) { genl_unregister_family(&axis_family); }
