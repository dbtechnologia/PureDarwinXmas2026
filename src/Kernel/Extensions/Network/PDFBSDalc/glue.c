/*
 * Copyright 2026, PureDarwin Project. All rights reserved.
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
// FreeBSD alc(4) on the fbsdkpi layer: the pci driver, and the phy drivers miibus picks from

#include <sys/bus.h>


extern driver_t *DRIVER_MODULE_NAME(alc, pci);
extern driver_t *DRIVER_MODULE_NAME(atphy, miibus);
extern driver_t *DRIVER_MODULE_NAME(ukphy, miibus);

HAIKU_FBSD_DRIVERS_GLUE(alc);
HAIKU_DRIVER_REQUIREMENTS(FBSD_TASKQUEUES | FBSD_FAST_TASKQUEUE);
NO_HAIKU_REENABLE_INTERRUPTS();

// the maker's phy, and the generic driver for anything else, the best probe wins as under FreeBSD's miibus
driver_t *
__haiku_select_miibus_driver(device_t dev)
{
	driver_t *drivers[] = {
		DRIVER_MODULE_NAME(atphy, miibus),
		DRIVER_MODULE_NAME(ukphy, miibus),
		NULL
	};
	return __haiku_probe_drivers(dev, drivers);
}

// alc takes a filter, which runs without this check
int
HAIKU_CHECK_DISABLE_INTERRUPTS(device_t dev)
{
	return 1;
}

void
__haiku_init_hardware()
{
	driver_t *drivers[] = {
		DRIVER_MODULE_NAME(alc, pci),
		NULL
	};
	_fbsd_init_hardware_pci(drivers);
}
