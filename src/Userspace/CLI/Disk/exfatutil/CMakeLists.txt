# exfat.util and the filesystem bundle that points diskarbitrationd at it

add_darwin_executable(exfat_util MACOSX_VERSION_MIN 26.5)
set_target_properties(exfat_util PROPERTIES OUTPUT_NAME exfat.util)

get_target_property(_exfatutil_opts exfat_util COMPILE_OPTIONS)
if(_exfatutil_opts)
    list(REMOVE_ITEM _exfatutil_opts -nostdinc)
    set_target_properties(exfat_util PROPERTIES COMPILE_OPTIONS "${_exfatutil_opts}")
endif()

# reads the format with the code of the kext
set(_exfat_kext ${CMAKE_SOURCE_DIR}/src/Kernel/Extensions/Filesystems/exfat)
target_sources(exfat_util PRIVATE exfat.util.c ${_exfat_kext}/exfat_core.c)

# keeps the SDK headers off the $UNIX2003 symbols libSystem does not export
target_compile_definitions(exfat_util PRIVATE __DARWIN_ONLY_UNIX_CONFORMANCE=1)

target_compile_options(exfat_util PRIVATE
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -fno-builtin
    -fno-stack-protector
)

target_include_directories(exfat_util PRIVATE
    ${_exfat_kext}
    ${CMAKE_SOURCE_DIR}/src/Kernel/xnu/bsd            # sys/loadable_fs.h
)

target_link_options(exfat_util PRIVATE
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem
)

add_dependencies(exfat_util libSystem_B_stub dyld)

# diskarbitrationd finds FSProbeExecutable in the bundle's Resources
install(TARGETS exfat_util
    DESTINATION System/Library/Filesystems/exfat.fs/Contents/Resources
    COMPONENT BaseSystem)
install(FILES exfat.fs/Contents/Info.plist
    DESTINATION System/Library/Filesystems/exfat.fs/Contents
    COMPONENT BaseSystem)
