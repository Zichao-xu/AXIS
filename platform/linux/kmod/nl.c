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

// One D011 command, carried out by the kernel core (kcore.c) under RTNL.
static int kif_cmd(struct sk_buff *skb, struct genl_info *info) {
    struct nlattr *a = info->attrs[AXIS_A_MSG];
    int cmd = info->genlhdr->cmd, err = -ENODEV;
    axis_kif_stats st;
    u32 rl = sizeof st;
    struct axis_kdev *ad;
    struct sk_buff *msg;
    void *hdr;
    if (!a) return -EINVAL;
    rtnl_lock();
    ad = dev_of(info);
    if (ad) err = kc_cmd(&ad->k, cmd, nla_data(a), nla_len(a), cmd == AXIS_KIF_GET_PEER ? &st : NULL, &rl);
    if (!err && cmd == AXIS_KIF_SET_DEV) WRITE_ONCE(ad->listener, info->snd_portid); // events go to the caller
    rtnl_unlock();
    if (err || cmd != AXIS_KIF_GET_PEER) return err;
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
void axis_nl_event(struct axis_kdev *ad, u32 kind, u32 lidx, const axis_kif_ep *from, const void *data, u32 len) {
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
    e->from = *from;
    if (len) memcpy(e->data, data, len);
    genlmsg_end(msg, hdr);
    genlmsg_unicast(dev_net(ad->dev), msg, portid);
}

static const struct genl_small_ops axis_ops[] = {
    { .cmd = AXIS_KIF_SET_DEV, .doit = kif_cmd, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_EDIT_PEER, .doit = kif_cmd, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_SET_PEER, .doit = kif_cmd, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_ADD_KEY, .doit = kif_cmd, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_SET_TX, .doit = kif_cmd, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_DEL_KEY, .doit = kif_cmd, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_SEND, .doit = kif_cmd, .flags = GENL_UNS_ADMIN_PERM },
    { .cmd = AXIS_KIF_GET_PEER, .doit = kif_cmd, .flags = GENL_UNS_ADMIN_PERM },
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
