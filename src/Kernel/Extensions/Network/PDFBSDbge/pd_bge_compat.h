/*
 * Copyright 2026, PureDarwin Project. All rights reserved.
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
// freebsd kpi calls bge and brgphy use that the haiku compat layer lacks, force-included into the driver
#ifndef PD_BGE_COMPAT_H
#define PD_BGE_COMPAT_H

#ifndef PAGE_SIZE
#define PAGE_SIZE	4096
#endif

#define device_set_descf(dev, fmt, ...) do { \
	char _desc[128]; \
	snprintf(_desc, sizeof(_desc), fmt, ## __VA_ARGS__); \
	device_set_desc_copy((dev), _desc); \
} while (0)

// there are no device hints to read an address from
#define resource_string_value(name, unit, res, value) ((void)(unit), *(value) = "", ENOENT)

// the bridges above the card are not in this layer's device tree. bge looks there for AMD's 8131 pci-x tunnel,
// from the time of the first Opterons, and stops at once
#define is_pci_device(dev) ((void)(dev), 0)

#define bpf_mtap_if(ifp, m) ETHER_BPF_MTAP(ifp, m)

#endif
