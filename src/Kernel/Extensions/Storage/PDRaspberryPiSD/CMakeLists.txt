# Raspberry Pi 3 / Pi 2 v1.2 Arasan SDHCI and VideoCore mailbox support.
add_kext_bundle(PDRaspberryPiSD.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDRaspberryPiSD BUNDLE_VERSION 1.0.0)
set_property(TARGET PDRaspberryPiSD.kext PROPERTY OUTPUT_NAME PDRaspberryPiSD)

target_sources(PDRaspberryPiSD.kext PRIVATE
    BCM2837SDHCI.cpp
    BCM2837SDHost.cpp
    BCM2837SDIODevice.cpp
    BCM2837Mailbox.cpp
)
target_include_directories(PDRaspberryPiSD.kext PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(PDRaspberryPiSD.kext PRIVATE
    xnu_kernel_private_headers
    IOStorageFamilyHeaders
)
target_compile_options(PDRaspberryPiSD.kext PRIVATE
    -Wno-sign-conversion -Wno-implicit-int-conversion -Wno-shorten-64-to-32
    -Wno-deprecated-declarations
)
set_property(TARGET PDRaspberryPiSD.kext PROPERTY CXX_STANDARD 14)

install(TARGETS PDRaspberryPiSD.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
