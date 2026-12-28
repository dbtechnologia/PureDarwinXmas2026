/*
 * Copyright 2026, PureDarwin Project. All rights reserved.
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
// mt76 registers its pci driver through linuxkpi at sysinit time

#include <sys/param.h>
#include <sys/bus.h>

void pd_lkpi_init_hardware(void);
void pd_lkpi_skb_limit_dma32(void);

HAIKU_FBSD_WLAN_DRIVERS_GLUE(mt76);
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

struct rtprio;
struct thread;

// sched_set_fifo_low() asks for this. mt76's transmit worker already runs at the
// network priority linuxkpi gave it when it started, so it stays there
int
rtp_to_pri(struct rtprio *rtp, struct thread *td)
{
	return 0;
}
