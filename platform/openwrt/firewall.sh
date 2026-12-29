#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Firewall for the AXIS tunnel: zone `axis` on axis* interfaces, forwarding to lan and wan,
# inbound UDP on the AXIS port. Leaves every other zone and rule alone. Idempotent.
PORT=${1:-51830}
uci -q get firewall.axis >/dev/null && exit 0
uci batch <<UCI
set firewall.axis=zone
set firewall.axis.name=axis
add_list firewall.axis.device='axis+'
set firewall.axis.input=ACCEPT
set firewall.axis.output=ACCEPT
set firewall.axis.forward=ACCEPT
set firewall.axis.mtu_fix=1
set firewall.axis_lan=forwarding
set firewall.axis_lan.src=axis
set firewall.axis_lan.dest=lan
set firewall.lan_axis=forwarding
set firewall.lan_axis.src=lan
set firewall.lan_axis.dest=axis
set firewall.axis_wan=forwarding
set firewall.axis_wan.src=axis
set firewall.axis_wan.dest=wan
set firewall.allow_axis=rule
set firewall.allow_axis.name=Allow-AXIS-Inbound
set firewall.allow_axis.src=wan
set firewall.allow_axis.proto=udp
set firewall.allow_axis.dest_port=$PORT
set firewall.allow_axis.target=ACCEPT
commit firewall
UCI
/etc/init.d/firewall reload
