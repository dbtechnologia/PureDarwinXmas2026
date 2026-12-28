include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")

set(PDFBSDMT76_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/glue.c")
foreach(src
    agg-rx.c channel.c dma.c eeprom.c mac80211.c mcu.c mmio.c
    mt76_connac3_mac.c mt76_connac_mac.c mt76_connac_mcu.c mt792x_core.c
    mt792x_dma.c mt792x_mac.c pci.c scan.c tx.c util.c wed.c mt7921/init.c
    mt7921/mac.c mt7921/main.c mt7921/mcu.c mt7921/pci.c mt7921/pci_mac.c
    mt7921/pci_mcu.c mt7925/init.c mt7925/mac.c mt7925/main.c mt7925/mcu.c
    mt7925/pci.c mt7925/pci_mac.c mt7925/pci_mcu.c mt7925/regd.c)
    list(APPEND PDFBSDMT76_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/mt76/${src}")
endforeach()

add_fbsdkpi_driver(PDFBSDmt76
    SHARED
    CLASS PDFBSDmt76
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDFBSDmt76
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    LINUXKPI
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/mt76"
    DEFINITIONS KBUILD_MODNAME=\"mt76\" LINUXKPI_VERSION=70000
        CONFIG_ARCH_DMA_ADDR_T_64BIT
    SOURCES ${PDFBSDMT76_SOURCES}
    XNU_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDFBSDEthernet.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDFBSDWlan.cpp"
)

# mt76's sources see a few linux and FreeBSD names first
target_compile_options(PDFBSDmt76_driver PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/pd_mt76_pre.h")

# the iokit class is an IO80211Controller, so the apple80211 requests reach it
target_include_directories(PDFBSDmt76.kext PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../IO80211Family")
target_compile_definitions(PDFBSDmt76.kext PRIVATE PDFBSD_WLAN=1)
add_dependencies(PDFBSDmt76.kext IO80211Family.kext)

# firmware comes from linux-firmware into /Library/Firmware/mediatek, see mt76FirmwareBuild in nix/image-contents.nix
