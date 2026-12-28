/*
 * Copyright 2026, PureDarwin Project. All rights reserved.
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
// ath10k registers its pci driver through linuxkpi at sysinit time

#include <sys/param.h>
#include <sys/bus.h>
#include <sys/sbuf.h>

void pd_lkpi_init_hardware(void);
void pd_lkpi_skb_limit_dma32(void);

HAIKU_FBSD_WLAN_DRIVERS_GLUE(ath10k);
HAIKU_DRIVER_REQUIREMENTS(FBSD_TASKQUEUES | FBSD_WLAN);
NO_HAIKU_FBSD_MII_DRIVER();
NO_HAIKU_REENABLE_INTERRUPTS();

// linuxkpi handlers run on haiku's interrupt thread, every interrupt is passed
// there, so this only works for message interrupts that cannot be shared
int
HAIKU_CHECK_DISABLE_INTERRUPTS(device_t dev)
{
	return 1;
}

void
__haiku_init_hardware()
{
	// the cards take 32 bit addresses only, FreeBSD's skb.mem_limit=1
	pd_lkpi_skb_limit_dma32();
	pd_lkpi_init_hardware();
}

// what ath10k's debug dumps call, not part of haiku's sbuf
void
sbuf_hexdump(struct sbuf *sb, const void *data, int length, const char *prefix, int flags)
{
	const unsigned char *p = data;

	for (int i = 0; i < length; i++) {
		if (i % 16 == 0)
			sbuf_printf(sb, "%s%s%04x ", i == 0 ? "" : "\n", prefix != NULL ? prefix : "", i);
		sbuf_printf(sb, " %02x", p[i]);
	}
}
