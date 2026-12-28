# Copyright 2026, PureDarwin Project. SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# freebsd bge (Broadcom: BCM57xx, NetXtreme and NetLink) on the fbsdkpi network
# layer, plain ifnet without iflib, phys through miibus
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")

set(PDFBSDBGE_NET "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/haiku/freebsd_network")
set(PDFBSDBGE_PHY "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/freebsd/dev/mii")
set(PDFBSDBGE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/glue.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/dev/bge/if_bge.c"
    # the shared layer leaves mii out, each mii driver links miibus and its phys as PDFBSDre does
    "${PDFBSDBGE_NET}/miibus.c"
    "${PDFBSDBGE_NET}/dev/mii/mii.c"
    "${PDFBSDBGE_NET}/dev/mii/mii_physubr.c"
    "${PDFBSDBGE_NET}/dev/mii/ukphy.c"
    "${PDFBSDBGE_NET}/dev/mii/ukphy_subr.c"
    "${PDFBSDBGE_PHY}/brgphy.c")

add_fbsdkpi_driver(PDFBSDbge
    SHARED
    CLASS PDFBSDbge
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDFBSDbge
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/freebsd"
        "${PDFBSDBGE_NET}/dev/mii" "${PDFBSDBGE_PHY}"
    SOURCES ${PDFBSDBGE_SOURCES})

# an undeclared call links to nothing and panics on first use, so it fails the build
target_compile_options(PDFBSDbge_driver PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/pd_bge_compat.h"
    -Werror=implicit-function-declaration -Werror=int-conversion -Werror=incompatible-pointer-types)
