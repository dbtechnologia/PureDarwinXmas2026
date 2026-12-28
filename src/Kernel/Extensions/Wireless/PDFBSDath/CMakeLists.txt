# SPDX-License-Identifier: MIT
# freebsd ath (atheros ar5212 to ar9287, ar938x, ar9485, ar946x, ar9565 and ar958x pci and pcie wifi cards) on fbsdkpi and net80211
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")

set(PDFBSDATH_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/glue.c")
# the ath_main, ath_hal, ath_rate and ath_dfs module sources from freebsd's sys/modules makefiles, without
# the ar5210 and ar5211 chips
foreach(src
    if_ath.c
    if_ath_debug.c
    if_ath_keycache.c
    if_ath_sysctl.c
    if_ath_tx.c
    if_ath_tx_ht.c
    if_ath_led.c
    if_ath_rx.c
    if_ath_tdma.c
    if_ath_beacon.c
    if_ath_rx_edma.c
    if_ath_tx_edma.c
    if_ath_spectral.c
    if_ath_btcoex.c
    if_ath_btcoex_mci.c
    if_ath_lna_div.c
    if_ath_ioctl.c
    if_ath_descdma.c
    if_ath_pci.c
    ah_osdep.c
    ath_rate/sample/sample.c
    ath_dfs/null/dfs_null.c
    ath_hal/ah.c
    ath_hal/ah_eeprom_9287.c
    ath_hal/ah_eeprom_v14.c
    ath_hal/ah_eeprom_v3.c
    ath_hal/ah_eeprom_v4k.c
    ath_hal/ah_regdomain.c
    ath_hal/ar5212/ar2413.c
    ath_hal/ar5212/ar2425.c
    ath_hal/ar5212/ar5111.c
    ath_hal/ar5212/ar5112.c
    ath_hal/ar5212/ar5212_ani.c
    ath_hal/ar5212/ar5212_attach.c
    ath_hal/ar5212/ar5212_beacon.c
    ath_hal/ar5212/ar5212_eeprom.c
    ath_hal/ar5212/ar5212_gpio.c
    ath_hal/ar5212/ar5212_interrupts.c
    ath_hal/ar5212/ar5212_keycache.c
    ath_hal/ar5212/ar5212_misc.c
    ath_hal/ar5212/ar5212_phy.c
    ath_hal/ar5212/ar5212_power.c
    ath_hal/ar5212/ar5212_recv.c
    ath_hal/ar5212/ar5212_reset.c
    ath_hal/ar5212/ar5212_rfgain.c
    ath_hal/ar5212/ar5212_xmit.c
    ath_hal/ar5212/ar5413.c
    ath_hal/ar5416/ar2133.c
    ath_hal/ar5416/ar5416_ani.c
    ath_hal/ar5416/ar5416_attach.c
    ath_hal/ar5416/ar5416_beacon.c
    ath_hal/ar5416/ar5416_btcoex.c
    ath_hal/ar5416/ar5416_cal.c
    ath_hal/ar5416/ar5416_cal_adcdc.c
    ath_hal/ar5416/ar5416_cal_adcgain.c
    ath_hal/ar5416/ar5416_cal_iq.c
    ath_hal/ar5416/ar5416_eeprom.c
    ath_hal/ar5416/ar5416_gpio.c
    ath_hal/ar5416/ar5416_interrupts.c
    ath_hal/ar5416/ar5416_keycache.c
    ath_hal/ar5416/ar5416_misc.c
    ath_hal/ar5416/ar5416_phy.c
    ath_hal/ar5416/ar5416_power.c
    ath_hal/ar5416/ar5416_radar.c
    ath_hal/ar5416/ar5416_recv.c
    ath_hal/ar5416/ar5416_reset.c
    ath_hal/ar5416/ar5416_spectral.c
    ath_hal/ar5416/ar5416_xmit.c
    ath_hal/ar9001/ar9160_attach.c
    ath_hal/ar9002/ar9280.c
    ath_hal/ar9002/ar9280_attach.c
    ath_hal/ar9002/ar9280_olc.c
    ath_hal/ar9002/ar9285.c
    ath_hal/ar9002/ar9285_attach.c
    ath_hal/ar9002/ar9285_btcoex.c
    ath_hal/ar9002/ar9285_cal.c
    ath_hal/ar9002/ar9285_diversity.c
    ath_hal/ar9002/ar9285_phy.c
    ath_hal/ar9002/ar9285_reset.c
    ath_hal/ar9002/ar9287.c
    ath_hal/ar9002/ar9287_attach.c
    ath_hal/ar9002/ar9287_cal.c
    ath_hal/ar9002/ar9287_olc.c
    ath_hal/ar9002/ar9287_reset.c
    ath_hal/ar9300/ar9300_ani.c
    ath_hal/ar9300/ar9300_attach.c
    ath_hal/ar9300/ar9300_beacon.c
    ath_hal/ar9300/ar9300_eeprom.c
    ath_hal/ar9300/ar9300_freebsd.c
    ath_hal/ar9300/ar9300_gpio.c
    ath_hal/ar9300/ar9300_interrupts.c
    ath_hal/ar9300/ar9300_keycache.c
    ath_hal/ar9300/ar9300_mci.c
    ath_hal/ar9300/ar9300_misc.c
    ath_hal/ar9300/ar9300_paprd.c
    ath_hal/ar9300/ar9300_phy.c
    ath_hal/ar9300/ar9300_power.c
    ath_hal/ar9300/ar9300_radar.c
    ath_hal/ar9300/ar9300_radio.c
    ath_hal/ar9300/ar9300_recv.c
    ath_hal/ar9300/ar9300_recv_ds.c
    ath_hal/ar9300/ar9300_reset.c
    ath_hal/ar9300/ar9300_spectral.c
    ath_hal/ar9300/ar9300_stub.c
    ath_hal/ar9300/ar9300_stub_funcs.c
    ath_hal/ar9300/ar9300_timer.c
    ath_hal/ar9300/ar9300_xmit.c
    ath_hal/ar9300/ar9300_xmit_ds.c
    )
    list(APPEND PDFBSDATH_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/dev/ath/${src}")
endforeach()

add_fbsdkpi_driver(PDFBSDath
    SHARED
    CLASS PDFBSDath
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDFBSDath
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    LINUXKPI
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/dev/ath" "${CMAKE_CURRENT_SOURCE_DIR}/dev/ath/ath_hal"
    SOURCES ${PDFBSDATH_SOURCES}
    XNU_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDFBSDEthernet.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDFBSDWlan.cpp"
)

# the iokit class is an IO80211Controller, so the apple80211 requests reach it
target_include_directories(PDFBSDath.kext PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../IO80211Family")
target_compile_definitions(PDFBSDath.kext PRIVATE PDFBSD_WLAN=1)
add_dependencies(PDFBSDath.kext IO80211Family.kext)

# the calibration is in the card's own eeprom, there is no firmware to load

# the few freebsd calls the haiku layer lacks, kept local to this driver
target_compile_options(PDFBSDath_driver PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/pd_ath_compat.h")
