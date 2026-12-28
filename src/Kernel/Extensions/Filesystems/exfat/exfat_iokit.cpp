// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <IOKit/IOService.h>
#include <mach/kmod.h>

extern "C" {
    int exfat_module_start(kmod_info_t *ki, void *data);
    int exfat_module_stop(kmod_info_t *ki, void *data);
}

class com_apple_filesystems_exfat : public IOService
{
    OSDeclareDefaultStructors(com_apple_filesystems_exfat)
public:
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
};

#define super IOService
OSDefineMetaClassAndStructors(com_apple_filesystems_exfat, IOService)

bool
com_apple_filesystems_exfat::start(IOService *provider)
{
    if (!super::start(provider))
        return false;
    if (exfat_module_start(NULL, NULL) != KERN_SUCCESS)
        return false;
    registerService();
    return true;
}

void
com_apple_filesystems_exfat::stop(IOService *provider)
{
    exfat_module_stop(NULL, NULL);
    super::stop(provider);
}
