# Copyright 2026, PureDarwin Project. SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# freebsd alc (Atheros and Killer: AR813x, AR815x, AR816x, AR817x, E2200, E2400 and E2500) on the fbsdkpi network
# layer, plain ifnet without iflib, phys through miibus
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")

set(PDFBSDALC_NET "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/haiku/freebsd_network")
set(PDFBSDALC_PHY "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/freebsd/dev/mii")
set(PDFBSDALC_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/glue.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/dev/alc/if_alc.c"
    # the shared layer leaves mii out, each mii driver links miibus and its phys as PDFBSDre does
    "${PDFBSDALC_NET}/miibus.c"
    "${PDFBSDALC_NET}/dev/mii/mii.c"
    "${PDFBSDALC_NET}/dev/mii/mii_physubr.c"
    "${PDFBSDALC_NET}/dev/mii/ukphy.c"
    "${PDFBSDALC_NET}/dev/mii/ukphy_subr.c"
    "${PDFBSDALC_PHY}/atphy.c")

add_fbsdkpi_driver(PDFBSDalc
    SHARED
    CLASS PDFBSDalc
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDFBSDalc
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/freebsd"
        "${PDFBSDALC_NET}/dev/mii"
    SOURCES ${PDFBSDALC_SOURCES})

# an undeclared call links to nothing and panics on first use, so it fails the build
target_compile_options(PDFBSDalc_driver PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/pd_alc_compat.h"
    -Werror=implicit-function-declaration -Werror=int-conversion -Werror=incompatible-pointer-types)
