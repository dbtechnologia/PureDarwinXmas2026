add_kext_bundle(exfat.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER com.apple.filesystems.exfat BUNDLE_VERSION 1.0
)
set_property(TARGET exfat.kext PROPERTY OUTPUT_NAME exfat)

target_sources(exfat.kext PRIVATE
    exfat_core.c
    exfat_vfs.c
    exfat_iokit.cpp
)

target_include_directories(exfat.kext PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(exfat.kext PRIVATE xnu_kernel_private_headers)
target_compile_definitions(exfat.kext PRIVATE KERNEL=1)
target_compile_options(exfat.kext PRIVATE -Wno-deprecated-declarations)
install(TARGETS exfat.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
