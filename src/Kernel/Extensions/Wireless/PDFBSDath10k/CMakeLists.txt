include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")

set(PDFBSDATH10K_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/glue.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/pd_crc32.c")
foreach(src
    debug.c dfs_pattern_detector.c dfs_pri_detector.c hw.c key.c main.c
    regd.c ath10k/bmi.c ath10k/ce.c ath10k/core.c ath10k/debug.c
    ath10k/htc.c ath10k/htt.c ath10k/htt_rx.c ath10k/htt_tx.c ath10k/hw.c
    ath10k/mac.c ath10k/p2p.c ath10k/pci.c ath10k/swap.c ath10k/txrx.c
    ath10k/wmi-tlv.c ath10k/wmi.c)
    list(APPEND PDFBSDATH10K_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/athk/${src}")
endforeach()

add_fbsdkpi_driver(PDFBSDath10k
    SHARED
    CLASS PDFBSDath10k
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDFBSDath10k
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    LINUXKPI
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/athk/ath10k" "${CMAKE_CURRENT_SOURCE_DIR}/athk"
    DEFINITIONS KBUILD_MODNAME=\"ath10k\" LINUXKPI_VERSION=70000
        LINUXKPI_WANT_LINUX_ACPI CONFIG_ATH10K_DEBUG CONFIG_ATH_DEBUG
    SOURCES ${PDFBSDATH10K_SOURCES}
    XNU_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDFBSDEthernet.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDFBSDWlan.cpp"
)

# the iokit class is an IO80211Controller, so the apple80211 requests reach it
target_include_directories(PDFBSDath10k.kext PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../IO80211Family")
target_compile_definitions(PDFBSDath10k.kext PRIVATE PDFBSD_WLAN=1)
add_dependencies(PDFBSDath10k.kext IO80211Family.kext)

# firmware comes from linux-firmware into /Library/Firmware/ath10k, see ath10kFirmwareBuild in nix/image-contents.nix
