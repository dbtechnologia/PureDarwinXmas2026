// SPDX-License-Identifier: MIT
// ath's pci attachment on fbsdkpi, the radio sits on net80211

#include "opt_ath.h"
#include "opt_wlan.h"

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/lock.h>
#include <sys/mutex.h>
#include <sys/malloc.h>
#include <sys/socket.h>

#include <machine/bus.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include <dev/ath/if_athvar.h>
#include <dev/ath/if_ath_misc.h>

HAIKU_FBSD_WLAN_DRIVER_GLUE(ath, if_ath_pci, pci)
HAIKU_DRIVER_REQUIREMENTS(FBSD_TASKQUEUES | FBSD_WLAN);
NO_HAIKU_FBSD_MII_DRIVER();

// Says whether the card raised the interrupt and masks it until ath_intr ran. It runs on the work loop
// thread, so the driver's locks are fine here. The cause has to be read before the mask goes on: with the
// interrupt off the card reports none.
int
HAIKU_CHECK_DISABLE_INTERRUPTS(device_t dev)
{
	struct ath_softc *sc = device_get_softc(dev);
	struct ath_hal *ah = sc->sc_ah;
	HAL_INT status = 0;

	// the line is shared, the first interrupts can come before ath_attach is through
	if (sc->sc_invalid || ah == NULL)
		return 0;

	ATH_PCU_LOCK(sc);
	if (sc->sc_invalid || !ath_hal_intrpend(ah)) {
		ATH_PCU_UNLOCK(sc);
		return 0;
	}
	ATH_LOCK(sc);
	ath_power_set_power_state(sc, HAL_PM_AWAKE);
	ATH_UNLOCK(sc);

	ath_hal_getisr(ah, &status);
	ath_hal_intrset(ah, 0);
	sc->sc_pd_status |= status;
	sc->sc_pd_masked = 1;
	ATH_PCU_UNLOCK(sc);

	ATH_LOCK(sc);
	ath_power_restore_power_state(sc);
	ATH_UNLOCK(sc);
	return 1;
}

// after ath_intr, unless something else is going to turn the interrupt on
void
HAIKU_REENABLE_INTERRUPTS(device_t dev)
{
	struct ath_softc *sc = device_get_softc(dev);
	struct ath_hal *ah = sc->sc_ah;
	HAL_INT mask;

	ATH_PCU_LOCK(sc);
	if (!sc->sc_pd_masked || sc->sc_invalid) {
		ATH_PCU_UNLOCK(sc);
		return;
	}
	sc->sc_pd_masked = 0;
	// a reset ends with its own ath_hal_intrset, and so does the one a fatal error has queued
	if (sc->sc_inreset_cnt == 0 && !sc->sc_pd_fatal && sc->sc_running) {
		mask = sc->sc_imask;
		// ath_intr keeps these off until the receiver is restarted, else they come back at once
		if (sc->sc_kickpcu)
			mask &= ~(HAL_INT_RXEOL | HAL_INT_RXORN);
		ATH_LOCK(sc);
		ath_power_set_power_state(sc, HAL_PM_AWAKE);
		ATH_UNLOCK(sc);
		ath_hal_intrset(ah, mask);
		ATH_LOCK(sc);
		ath_power_restore_power_state(sc);
		ATH_UNLOCK(sc);
	}
	sc->sc_pd_fatal = 0;
	ATH_PCU_UNLOCK(sc);
}
