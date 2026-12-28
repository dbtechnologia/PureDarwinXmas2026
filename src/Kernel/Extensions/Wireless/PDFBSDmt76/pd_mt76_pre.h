/*
 * Copyright 2026, PureDarwin Project. All rights reserved.
 * Distributed under the terms of the MIT License.
 */
// included ahead of every mt76 source, after pd_lkpi_pre.h
#ifndef _PD_MT76_PRE_H
#define _PD_MT76_PRE_H

// kthread_run() starts its thread stopped. The value is FreeBSD's, from its sys/unistd.h
#ifndef RFSTOPPED
#define RFSTOPPED (1 << 17)
#endif

#include <linux/ctype.h>

// linuxkpi's net/netlink.h pulls in FreeBSD's netlink, which this layer does not have. mt76 only names
// these types in its test mode, which is not built
#define _LINUXKPI_NET_NETLINK_H
struct nla_policy {
};
struct netlink_callback {
	int args[8];
};

#endif
