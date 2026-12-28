/*
 * Copyright 2026, PureDarwin Project. All rights reserved.
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
// FreeBSD bge(4) on the fbsdkpi layer: the pci driver, and the phy drivers miibus picks from

#include <sys/bus.h>
#include <sys/param.h>
#include <sys/endian.h>
#include <sys/socket.h>
#include <sys/taskqueue.h>
#include <machine/bus.h>
#include <sys/rman.h>
#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>
#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>
#include <dev/bge/if_bgereg.h>

extern driver_t *DRIVER_MODULE_NAME(bge, pci);
extern driver_t *DRIVER_MODULE_NAME(brgphy, miibus);
extern driver_t *DRIVER_MODULE_NAME(ukphy, miibus);

HAIKU_FBSD_DRIVERS_GLUE(bge);
HAIKU_DRIVER_REQUIREMENTS(FBSD_TASKQUEUES | FBSD_FAST_TASKQUEUE);
NO_HAIKU_REENABLE_INTERRUPTS();

// the maker's phy, and the generic driver for anything else, the best probe wins as under FreeBSD's miibus
driver_t *
__haiku_select_miibus_driver(device_t dev)
{
	driver_t *drivers[] = {
		DRIVER_MODULE_NAME(brgphy, miibus),
		DRIVER_MODULE_NAME(ukphy, miibus),
		NULL
	};
	return __haiku_probe_drivers(dev, drivers);
}

// msi goes to a filter, which runs without this check. The cards without msi share intx: the pci state register
// says whether the interrupt is the card's, a nonzero mailbox write holds it and bge_intr writes the zero
int
HAIKU_CHECK_DISABLE_INTERRUPTS(device_t dev)
{
	struct bge_softc *sc = device_get_softc(dev);

	if ((pci_read_config(dev, BGE_PCI_PCISTATE, 4) & BGE_PCISTATE_INTR_STATE) != 0)
		return 0;
	if (sc->bge_asicrev == BGE_ASICREV_BCM5906)
		CSR_WRITE_4(sc, BGE_MBX_IRQ0_LO + BGE_LPMBX_IRQ0_HI - BGE_MBX_IRQ0_HI, 1);
	else
		CSR_WRITE_4(sc, BGE_MBX_IRQ0_LO, 1);
	return 1;
}

void
__haiku_init_hardware()
{
	driver_t *drivers[] = {
		DRIVER_MODULE_NAME(bge, pci),
		NULL
	};
	_fbsd_init_hardware_pci(drivers);
}
