/*
 * Copyright 2026, PureDarwin Project. All rights reserved.
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
// freebsd kpi calls alc uses that the haiku compat layer lacks, force-included into the driver
#ifndef PD_ALC_COMPAT_H
#define PD_ALC_COMPAT_H

// true when the device has a pci power management capability
#define pci_has_pm(dev) ({ int _pm_reg; pci_find_cap((dev), PCIY_PMG, &_pm_reg) == 0; })

// clear any pending pme and set PME_En in the power management status register
#define pci_enable_pme(dev) do { \
	int _pm_reg; \
	if (pci_find_cap((dev), PCIY_PMG, &_pm_reg) == 0) { \
		uint16_t _st = pci_read_config((dev), _pm_reg + PCIR_POWER_STATUS, 2); \
		_st |= PCIM_PSTAT_PME | PCIM_PSTAT_PMEENABLE; \
		pci_write_config((dev), _pm_reg + PCIR_POWER_STATUS, _st, 2); \
	} \
} while (0)

#endif
