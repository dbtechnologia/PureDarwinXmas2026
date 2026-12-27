// SPDX-License-Identifier: MIT
// freebsd kpi calls ath uses that the haiku compat layer lacks, force-included into the driver
#ifndef PD_ATH_COMPAT_H
#define PD_ATH_COMPAT_H

// mach-o section names for the hardware layer's sets of chips and radios
#define __PDSET_ah_chips	"ath_chips"
#define __PDSET_ah_rfs		"ath_rfs"

// device hints, there are none here: ath looks for a bluetooth coexistence profile
#define resource_string_value(name, unit, key, result)	((void)(result), ENOENT)

#endif
