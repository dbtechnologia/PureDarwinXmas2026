// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
#include <IOKit/IOLib.h>
#include <IOKit/IODMACommand.h>
#include <libkern/OSAtomic.h>
#include <kern/thread.h>
#include "AppleUSBEHCI.h"
#include "../USBDMAAlias.h"

#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/RootDomain.h>

#define super IOUSBControllerV3
OSDefineMetaClassAndStructors(AppleUSBEHCI, IOUSBControllerV3)

#define kAssignedAddrKey "assigned-addresses"
#define EHCI_MMIO32_FALLBACK_BASE 0xF1000000ULL

/*
 * Every qTD pointer the controller follows has its low 5 bits reserved, so a
 * qTD must start on a 32-byte boundary. The structure itself is 52 bytes (13
 * dwords: the 8 hardware ones plus the five extended 64-bit buffer pointers),
 * so spacing the pool by sizeof() puts every qTD after the first at an address
 * the controller silently rounds down into the middle of its predecessor - it
 * then finds an inactive descriptor there and the queue stops without error.
 */
#define kEHCIqTDStride 64U
// queue heads need the same alignment, a page holds one for each slot
#define kEHCIInQHStride 128U

static void
EHCI_Log(const char *fmt, ...)
{
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf) - 1, fmt, args);
    va_end(args);
    kprintf("[AppleUSBEHCI] %s\n", buf);
}

// for what goes wrong on a real machine, where kprintf has no port to come out of
static void
EHCI_Error(const char *fmt, ...)
{
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf) - 1, fmt, args);
    va_end(args);
    IOLog("[AppleUSBEHCI] %s\n", buf);
}

bool AppleUSBEHCI::init(OSDictionary *propTable)
{
    if (!super::init(propTable))
        return false;

    _device = NULL;
    _transferLock = NULL;
    _inLock = NULL;
    _inOrder = 0;
    _inThreadRunning = false;
    bzero(_inSlots, sizeof(_inSlots));
    _bulkDMA = NULL;
    _barDesc = NULL;
    _deviceBase = NULL;
    _dmaCoherent = true;
    _asyncQHMap = NULL;
    _qTDMap = NULL;
    _periodicListMap = NULL;
    _intrQHMap = NULL;
    _intrTDMap = NULL;
    _capRegs = NULL;
    _opRegs = NULL;
    _frameNumber = 0;
    _bandwidthAvailable = 0;
    _capLength = 0;
    _rootHubPorts = 0;
    _uimInitialized = false;
    _restartNotifier = NULL;
    _asyncQHMem = NULL;
    _asyncQH = NULL;
    _asyncQHPhys = 0;
    _qTDMem = NULL;
    _qTDPool = NULL;
    _qTDPoolPhys = 0;
    _periodicListMem = NULL;
    _periodicList = NULL;
    _periodicListPhys = 0;
    _intrQHMem = NULL;
    _intrTDMem = NULL;
    bzero(_portAddress, sizeof(_portAddress));
    bzero(_addrState, sizeof(_addrState));
    bzero(_addrDevice, sizeof(_addrDevice));
    bzero(_addrParent, sizeof(_addrParent));
    bzero(_addrParentPort, sizeof(_addrParentPort));
    bzero(_hubPortCount, sizeof(_hubPortCount));
    bzero(_hubPowerGoodMs, sizeof(_hubPowerGoodMs));
    bzero(_hubMultiTT, sizeof(_hubMultiTT));
    bzero(_hubPortRetries, sizeof(_hubPortRetries));
    bzero(_addrMaxPacket, sizeof(_addrMaxPacket));
    bzero(_intrDataToggle, sizeof(_intrDataToggle));
    _nextAddress = 1;
    _enumRunning = false;
    return true;
}

bool AppleUSBEHCI::start(IOService *provider)
{
    if (!super::start(provider))
        return false;

    _transferLock = IOLockAlloc();
    _inLock = IOLockAlloc();
    if (!_transferLock || !_inLock)
        return false;
    _bulkTrace = 0;
    PE_parse_boot_argn("pdehcitrace", &_bulkTrace, sizeof(_bulkTrace));

    _device = OSDynamicCast(IOPCIDevice, provider);
    if (_device) {
        _device->retain();
        _device->setMemoryEnable(true);
        _device->setBusMasterEnable(true);

        UInt16 vendor = _device->configRead16(kIOPCIConfigVendorID);
        UInt16 device = _device->configRead16(kIOPCIConfigDeviceID);
        UInt32 classCode = _device->configRead32(kIOPCIConfigRevisionID) >> 8;
        EHCI_Log("start provider=%p pci%x,%x pciclass,%06x", provider, vendor, device, classCode);

        if (!mapEHCIRegisters(_device)) {
            EHCI_Error("failed to map BAR0");
            return false;
        }
    } else {
        // soc controller published by the platform expert, registers in device memory 0
        _dmaCoherent = false;
        EHCI_Log("start provider=%p platform %s", provider, provider->getName());
        if (!mapPlatformRegisters(provider)) {
            EHCI_Log("failed to map platform registers");
            return false;
        }
    }

    _capLength = capRead8(kEHCICapLength);
    UInt16 version = capRead16(kEHCIHCIVersion);
    UInt32 hcs = capRead32(kEHCIHCSParams);
    UInt32 hcc = capRead32(kEHCIHCCParams);
    _hccParams = hcc;
    _rootHubPorts = EHCI_HCS_N_PORTS(hcs);

    EHCI_Log("caplen=%u version=%04x hcs=%08x hcc=%08x ports=%u eecp=%02x",
             _capLength, version, hcs, hcc, _rootHubPorts, EHCI_HCC_EECP(hcc));
    EHCI_Log("initial USBCMD=%08x USBSTS=%08x USBINTR=%08x CONFIGFLAG=%08x",
             opRead32(kEHCIUSBCmd), opRead32(kEHCIUSBSts),
             opRead32(kEHCIUSBIntr), opRead32(kEHCIConfigFlag));

    if (_capLength < 0x10 || version == 0xffff || version == 0) {
        EHCI_Error("invalid EHCI capability block");
        return false;
    }

    if (_device)
        claimBIOSOwnership();
    if (!resetController()) {
        EHCI_Error("controller halt/reset failed");
        return false;
    }

    if (!setupAsyncSchedule()) {
        EHCI_Log("async schedule allocation failed");
        return false;
    }
    if (!setupPeriodicSchedule()) {
        EHCI_Log("periodic schedule allocation failed");
        return false;
    }

    EHCI_Log("after reset USBCMD=%08x USBSTS=%08x USBINTR=%08x CONFIGFLAG=%08x",
             opRead32(kEHCIUSBCmd), opRead32(kEHCIUSBSts),
             opRead32(kEHCIUSBIntr), opRead32(kEHCIConfigFlag));

    /*
     * When the controller advertises 64-bit addressing (HCCPARAMS bit 0), every
     * QH and qTD pointer it follows is formed as {CTRLDSSEGMENT, 32-bit value},
     * so this register supplies the upper half of all of them. All the schedule
     * memory here is allocated below 4 GB, so the correct value is zero - but it
     * has to be written, because whatever the firmware left behind is used
     * otherwise and the controller then fetches queue heads from the wrong 4 GB
     * region. It advances nothing, reports nothing, and every qTD stays Active.
     *
     * QEMU's EHCI does not set the 64-bit bit, so this is invisible there and
     * only shows up on real hardware - Intel PCH parts do set it.
     */
    if (_hccParams & kEHCIHCCParams64Bit) {
        opWrite32(kEHCICtrlDSegment, 0);
        EHCI_Log("64-bit capable, CTRLDSSEGMENT=%08x", opRead32(kEHCICtrlDSegment));
    }

    opWrite32(kEHCIConfigFlag, 1);
    if (!runController(true)) {
        EHCI_Error("controller failed to run");
        return false;
    }
    enablePeriodicSchedule(true);

    // with port power control the ports leave reset unpowered and never see a connect
    for (UInt32 p = 1; p <= _rootHubPorts; p++) {
        UInt32 st = portRead32(p);
        if (!(st & kEHCIPortSCPower))
            portWrite32(p, (st & ~kEHCIPortSCChangeMask) | kEHCIPortSCPower);
    }
    IOSleep(20);

    _uimInitialized = true;
    _enumRunning = true;
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start((thread_continue_t)&AppleUSBEHCI::enumThreadEntry,
                            this, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        EHCI_Log("failed to start enumeration thread");
    }
    _inThreadRunning = true;
    retain();
    if (kernel_thread_start((thread_continue_t)&AppleUSBEHCI::inThreadEntry, this, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        EHCI_Error("failed to start the read thread");
        _inThreadRunning = false;
        release();
    }

    registerService();
    // a restart, a power off or the watchdog deadline halts the controller, no dma outlives this kernel
    setProperty("pd-quiesce", true);
    _restartNotifier = registerPrioritySleepWakeInterest(&AppleUSBEHCI::restartHandler, this, NULL);
    EHCI_Log("started");
    return true;
}

void AppleUSBEHCI::stop(IOService *provider)
{
    if (_restartNotifier) {
        _restartNotifier->remove();
        _restartNotifier = NULL;
    }
    _enumRunning = false;
    UIMFinalize();
    // the reads still out end with no device
    for (int i = 0; _inThreadRunning && i < 200; i++)
        IOSleep(10);
    super::stop(provider);
}

void AppleUSBEHCI::free()
{
    if (_transferLock) {
        IOLockFree(_transferLock);
        _transferLock = NULL;
    }
    if (_inLock) {
        IOLockFree(_inLock);
        _inLock = NULL;
    }
    OSSafeReleaseNULL(_bulkDMA);
    releaseHardwareResources();
    super::free();
}

// soc ehci blocks only answer 32-bit reads, so narrow reads come out of the word
UInt8 AppleUSBEHCI::capRead8(UInt32 offset)
{
    UInt32 word = *(volatile UInt32 *)(_capRegs + (offset & ~3U));
    return (UInt8)(word >> ((offset & 3U) * 8));
}

UInt16 AppleUSBEHCI::capRead16(UInt32 offset)
{
    UInt32 word = *(volatile UInt32 *)(_capRegs + (offset & ~3U));
    return (UInt16)(word >> ((offset & 2U) * 8));
}

UInt32 AppleUSBEHCI::capRead32(UInt32 offset)
{
    return *(volatile UInt32 *)(_capRegs + offset);
}

UInt32 AppleUSBEHCI::opRead32(UInt32 offset)
{
    return *(volatile UInt32 *)(_opRegs + offset);
}

void AppleUSBEHCI::opWrite32(UInt32 offset, UInt32 value)
{
    // descriptors written through the write-combine alias must land first
    usbDMAWriteBarrier();
    *(volatile UInt32 *)(_opRegs + offset) = value;
    /* Full barrier after an MMIO write. __sync_synchronize() rather than
     * a bare mfence so this controller also builds for arm64, where
     * EHCI/OHCI are common on-SoC. */
    __sync_synchronize();
}

bool AppleUSBEHCI::mapEHCIRegisters(IOPCIDevice *provider)
{
    if (!provider)
        return false;

    IOMemoryMap *map = provider->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (!map) {
        IODeviceMemory *range = provider->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
        if (range && range->getLength())
            map = range->map(kIOMapAnywhere);
    }

    if (!map) {
        OSData *assigned = OSDynamicCast(OSData, provider->copyProperty(kAssignedAddrKey));
        if (assigned) {
            const UInt8 *bytes = (const UInt8 *)assigned->getBytesNoCopy();
            UInt32 length = (UInt32)assigned->getLength();
            for (UInt32 off = 0; off + sizeof(IOPCIPhysicalAddress) <= length;
                 off += sizeof(IOPCIPhysicalAddress)) {
                const IOPCIPhysicalAddress *addr =
                    (const IOPCIPhysicalAddress *)(bytes + off);
                if (addr->physHi.s.registerNum != kIOPCIConfigBaseAddress0)
                    continue;
                if (addr->physHi.s.space == 1)
                    continue;

                UInt64 base = ((UInt64)addr->physMid << 32) | addr->physLo;
                UInt64 size = ((UInt64)addr->lengthHi << 32) | addr->lengthLo;
                EHCI_Log("assigned-addresses BAR0 space=%u base=0x%llx size=0x%llx",
                         addr->physHi.s.space, (unsigned long long)base,
                         (unsigned long long)size);
                if (!base)
                    continue;
                if (size < 0x1000)
                    size = 0x1000;

                _barDesc = IOMemoryDescriptor::withPhysicalAddress(
                    (IOPhysicalAddress)base, (IOByteCount)size,
                    kIODirectionNone | kIOMemoryMapperNone);
                if (_barDesc)
                    map = _barDesc->map(kIOMapAnywhere);
                if (map)
                    break;
                if (_barDesc) {
                    _barDesc->release();
                    _barDesc = NULL;
                }
            }
            assigned->release();
        }
    }

    if (!map) {
        UInt16 savedCmd = provider->configRead16(kIOPCIConfigCommand);
        UInt32 savedBar0 = provider->configRead32(kIOPCIConfigBaseAddress0);
        UInt32 savedBar1 = provider->configRead32(kIOPCIConfigBaseAddress1);
        bool is64 = (savedBar0 & 0x6U) == 0x4U;
        UInt64 base = 0;
        if (!(savedBar0 & 1U) && (savedBar0 & ~0x0fU) && savedBar0 != 0xffffffffU) {
            base = savedBar0 & ~0x0fULL;
            if (is64)
                base |= ((UInt64)savedBar1 << 32);
        }

        provider->configWrite16(kIOPCIConfigCommand, savedCmd & ~(UInt16)0x2);
        provider->configWrite32(kIOPCIConfigBaseAddress0, 0xffffffffU);
        UInt32 sizeMaskLo = provider->configRead32(kIOPCIConfigBaseAddress0);
        UInt32 sizeMaskHi = 0xffffffffU;
        if (is64) {
            provider->configWrite32(kIOPCIConfigBaseAddress1, 0xffffffffU);
            sizeMaskHi = provider->configRead32(kIOPCIConfigBaseAddress1);
        }
        provider->configWrite32(kIOPCIConfigBaseAddress0, savedBar0);
        if (is64)
            provider->configWrite32(kIOPCIConfigBaseAddress1, savedBar1);

        UInt64 mask = ((UInt64)sizeMaskHi << 32) | (sizeMaskLo & ~0x0fULL);
        UInt64 size = mask ? (~mask + 1) : 0;
        EHCI_Log("BAR0 sizing: saved=%08x:%08x is64=%u mask=%08x:%08x size=0x%llx",
                 savedBar1, savedBar0, is64, sizeMaskHi, sizeMaskLo,
                 (unsigned long long)size);

        if (!size || size > 0x1000000ULL)
            size = 0x1000;

        if (!base) {
            base = (EHCI_MMIO32_FALLBACK_BASE + (size - 1)) & ~(size - 1);
            provider->configWrite32(kIOPCIConfigBaseAddress0,
                                    (UInt32)(base & 0xfffffff0U) | (savedBar0 & 0x0fU));
            if (is64)
                provider->configWrite32(kIOPCIConfigBaseAddress1, (UInt32)(base >> 32));
            EHCI_Log("assigned fallback BAR0 base=0x%llx size=0x%llx",
                     (unsigned long long)base, (unsigned long long)size);
        }

        provider->configWrite16(kIOPCIConfigCommand, savedCmd | 0x2 | 0x4);
        _barDesc = IOMemoryDescriptor::withPhysicalAddress(
            (IOPhysicalAddress)base, (IOByteCount)size,
            kIODirectionNone | kIOMemoryMapperNone);
        if (_barDesc)
            map = _barDesc->map(kIOMapAnywhere);
    }

    if (!map) {
        UInt32 bar0 = provider->configRead32(kIOPCIConfigBaseAddress0);
        if (!(bar0 & 1U) && (bar0 & ~0x0fU) && bar0 != 0xffffffffU) {
            UInt64 base = bar0 & ~0x0fULL;
            if ((bar0 & 0x6U) == 0x4U)
                base |= ((UInt64)provider->configRead32(kIOPCIConfigBaseAddress1) << 32);
            _barDesc = IOMemoryDescriptor::withPhysicalAddress(
                (IOPhysicalAddress)base, 0x1000, kIODirectionNone | kIOMemoryMapperNone);
            if (_barDesc)
                map = _barDesc->map(kIOMapAnywhere);
            EHCI_Log("config BAR0 fallback base=0x%llx map=%p",
                     (unsigned long long)base, map);
        }
    }

    if (!map)
        return false;

    _deviceBase = map;
    _capRegs = (volatile UInt8 *)map->getVirtualAddress();
    _capLength = capRead8(kEHCICapLength);
    _opRegs = _capRegs + _capLength;
    EHCI_Log("mapped BAR0 virt=%p len=%llu caplen=%u",
             _capRegs, (unsigned long long)map->getLength(), _capLength);
    return true;
}

bool AppleUSBEHCI::mapPlatformRegisters(IOService *provider)
{
    IOMemoryMap *map = provider->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache);
    if (!map)
        return false;

    _deviceBase = map;
    _capRegs = (volatile UInt8 *)map->getVirtualAddress();
    _capLength = capRead8(kEHCICapLength);
    _opRegs = _capRegs + _capLength;
    EHCI_Log("mapped platform regs phys=%llx virt=%p len=%llu caplen=%u",
             (unsigned long long)map->getPhysicalAddress(), _capRegs,
             (unsigned long long)map->getLength(), _capLength);
    return true;
}

void AppleUSBEHCI::claimBIOSOwnership(void)
{
    UInt32 hcc = capRead32(kEHCIHCCParams);
    UInt8 eecp = EHCI_HCC_EECP(hcc);
    if (!eecp || eecp < 0x40)
        return;

    for (UInt8 off = eecp; off; ) {
        UInt32 cap = _device->configRead32(off);
        UInt8 capId = cap & 0xffU;
        UInt8 next = (cap >> 8) & 0xffU;
        if (capId == 1) {
            EHCI_Log("legacy support cap @%02x value=%08x", off, cap);
            _device->configWrite32(off, cap | (1U << 24));
            for (int i = 0; i < 100; i++) {
                cap = _device->configRead32(off);
                if (!(cap & (1U << 16)) && (cap & (1U << 24)))
                    break;
                IOSleep(10);
            }
            if (cap & (1U << 16)) {
                // firmware that never lets go is overruled, two owners would fight over the ports
                EHCI_Error("firmware kept the controller, legacy support %08x, taking it", cap);
                _device->configWrite32(off, (cap & ~(1U << 16)) | (1U << 24));
            }
            // no more SMIs for port changes and ownership, or the firmware keeps handling USB behind us (ehci 2.1.8)
            _device->configWrite32(off + 4, 0);
            EHCI_Log("legacy support after handoff value=%08x control=%08x", _device->configRead32(off),
                     _device->configRead32(off + 4));
            if (next && next >= 0x40)
                off = next;
            else
                break;
        } else {
            if (next && next >= 0x40)
                off = next;
            else
                break;
        }
    }
}

bool AppleUSBEHCI::haltController(void)
{
    UInt32 cmd = opRead32(kEHCIUSBCmd);
    cmd &= ~(kEHCIUSBCmdRunStop | kEHCIUSBCmdAsyncEnable | kEHCIUSBCmdPeriodicEnable);
    opWrite32(kEHCIUSBCmd, cmd);
    opWrite32(kEHCIUSBIntr, 0);

    for (int i = 0; i < 100; i++) {
        if (opRead32(kEHCIUSBSts) & kEHCIUSBStsHalted)
            return true;
        IOSleep(10);
    }
    return false;
}

// No sleeping here, the watchdog calls it with the scheduler stuck. The reads still out end with no device
void AppleUSBEHCI::quiesce(void)
{
    _enumRunning = false;
    _uimInitialized = false;
    if (!_opRegs)
        return;
    opWrite32(kEHCIUSBCmd, opRead32(kEHCIUSBCmd) &
              ~(kEHCIUSBCmdRunStop | kEHCIUSBCmdAsyncEnable | kEHCIUSBCmdPeriodicEnable));
    for (int i = 0; i < 2000 && !(opRead32(kEHCIUSBSts) & kEHCIUSBStsHalted); i++)
        IODelay(10);
    // the firmware finds the ports as after a reset
    opWrite32(kEHCIConfigFlag, 0);
}

IOReturn AppleUSBEHCI::restartHandler(void *target, void *, UInt32 messageType, IOService *, void *, vm_size_t)
{
    if (messageType == kIOMessageSystemWillRestart || messageType == kIOMessageSystemWillPowerOff)
        ((AppleUSBEHCI *)target)->quiesce();
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::message(UInt32 type, IOService *provider, void *argument)
{
    if (type == kIOMessageSystemWillRestart || type == kIOMessageSystemWillPowerOff) {
        quiesce();
        return kIOReturnSuccess;
    }
    return super::message(type, provider, argument);
}

bool AppleUSBEHCI::resetController(void)
{
    if (!haltController())
        return false;

    UInt32 cmd = opRead32(kEHCIUSBCmd);
    opWrite32(kEHCIUSBCmd, cmd | kEHCIUSBCmdHCReset);
    for (int i = 0; i < 100; i++) {
        if (!(opRead32(kEHCIUSBCmd) & kEHCIUSBCmdHCReset))
            return true;
        IOSleep(10);
    }
    return false;
}

bool AppleUSBEHCI::setupAsyncSchedule(void)
{
    _asyncQHMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryUnshared | kIODirectionInOut, kEHCIPageSize,
        0x00000000fffff000ULL);
    if (!_asyncQHMem || _asyncQHMem->prepare() != kIOReturnSuccess)
        return false;

    _asyncQH = (EHCIAsyncQueueHeadPtr)usbDMAAlias(_asyncQHMem, _dmaCoherent, &_asyncQHMap);
    if (!_asyncQH)
        return false;
    _asyncQHPhys = (USBPhysicalAddress32)_asyncQHMem->getPhysicalAddress();
    bzero(_asyncQH, kEHCIPageSize);

    _qTDMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryUnshared | kIODirectionInOut, kEHCIPageSize,
        0x00000000fffff000ULL);
    if (!_qTDMem || _qTDMem->prepare() != kIOReturnSuccess)
        return false;

    _qTDPool = (EHCIGeneralTransferDescriptorSharedPtr)usbDMAAlias(_qTDMem, _dmaCoherent, &_qTDMap);
    if (!_qTDPool)
        return false;
    _qTDPoolPhys = (USBPhysicalAddress32)_qTDMem->getPhysicalAddress();
    bzero(_qTDPool, kEHCIPageSize);

    _asyncQH->horizLinkPtr = HostToUSBLong((_asyncQHPhys & kEHCILinkPointerMask) | kEHCILinkTypeQH);
    _asyncQH->endpointCaps = HostToUSBLong(kEHCIQHHead | kEHCIQHDTC |
                                           kEHCIQHEndpointSpeedHigh |
                                           (64U << kEHCIQHMaxPacketShift));
    _asyncQH->endpointSplitCaps = 0;
    _asyncQH->currentqTDPtr = 0;
    _asyncQH->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);

    opWrite32(kEHCIAsyncListAddr, _asyncQHPhys & kEHCILinkPointerMask);
    EHCI_Log("async schedule QH virt=%p phys=%08x qTD virt=%p phys=%08x ASYNCLISTADDR=%08x",
             _asyncQH, _asyncQHPhys, _qTDPool, _qTDPoolPhys, opRead32(kEHCIAsyncListAddr));
    return true;
}

bool AppleUSBEHCI::setupPeriodicSchedule(void)
{
    _periodicListMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        kEHCIPageSize, 0x00000000fffff000ULL);
    _intrQHMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        kEHCIPageSize, 0x00000000fffff000ULL);
    _intrTDMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        kEHCIPageSize, 0x00000000fffff000ULL);
    if (!_periodicListMem || !_intrQHMem || !_intrTDMem)
        return false;
    if (_periodicListMem->prepare() != kIOReturnSuccess ||
        _intrQHMem->prepare() != kIOReturnSuccess ||
        _intrTDMem->prepare() != kIOReturnSuccess)
        return false;

    _periodicList = (volatile USBPhysicalAddress32 *)usbDMAAlias(_periodicListMem, _dmaCoherent,
                                                                 &_periodicListMap);
    _periodicListPhys = (USBPhysicalAddress32)_periodicListMem->getPhysicalAddress();
    UInt8 *qhs = (UInt8 *)usbDMAAlias(_intrQHMem, _dmaCoherent, &_intrQHMap);
    UInt8 *tds = (UInt8 *)usbDMAAlias(_intrTDMem, _dmaCoherent, &_intrTDMap);
    if (!_periodicList || !qhs || !tds)
        return false;
    USBPhysicalAddress32 qhPhys = (USBPhysicalAddress32)_intrQHMem->getPhysicalAddress();
    USBPhysicalAddress32 tdPhys = (USBPhysicalAddress32)_intrTDMem->getPhysicalAddress();
    bzero((void *)_periodicList, kEHCIPageSize);
    bzero(qhs, kEHCIPageSize);
    bzero(tds, kEHCIPageSize);

    // every frame runs down all the queue heads, the idle ones are halted
    for (UInt32 i = 0; i < kEHCIInSlots; i++) {
        EHCIInSlot *slot = &_inSlots[i];
        slot->qh = (EHCIQueueHeadSharedPtr)(qhs + i * kEHCIInQHStride);
        slot->td = (EHCIGeneralTransferDescriptorSharedPtr)(tds + i * kEHCIqTDStride);
        slot->tdPhys = tdPhys + i * kEHCIqTDStride;
        USBPhysicalAddress32 next = qhPhys + (i + 1) * kEHCIInQHStride;
        slot->qh->horizLinkPtr = i + 1 < kEHCIInSlots
            ? HostToUSBLong((next & kEHCILinkPointerMask) | kEHCILinkTypeQH) : HostToUSBLong(kEHCILinkTerminate);
        slot->qh->endpointCaps = HostToUSBLong(kEHCIQHEndpointSpeedHigh | (8U << kEHCIQHMaxPacketShift));
        slot->qh->endpointSplitCaps = HostToUSBLong(1U << kEHCIQHMultShift);
        slot->qh->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
        slot->qh->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
        slot->qh->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);
    }
    for (UInt32 i = 0; i < kEHCIFrameListEntries; i++)
        _periodicList[i] = HostToUSBLong((qhPhys & kEHCILinkPointerMask) | kEHCILinkTypeQH);

    opWrite32(kEHCIPeriodicListBase, _periodicListPhys);
    EHCI_Log("periodic schedule fl=%08x QH=%08x qTD=%08x", _periodicListPhys, qhPhys, tdPhys);
    return true;
}

// one poll step: spin for the first few ms so a completion shows up within microseconds, then sleep
static inline void ehciPollStep(UInt64 *waitedUs)
{
    if (*waitedUs < 4000) {
        IODelay(10);
        *waitedUs += 10;
    } else {
        // a sleep of 1 ms often lasts several, counting it as one made a limit of 20 seconds last over 30
        uint64_t before = mach_absolute_time(), ns = 0;
        IOSleep(1);
        absolutetime_to_nanoseconds(mach_absolute_time() - before, &ns);
        *waitedUs += ns / 1000 + 1;
    }
}

bool AppleUSBEHCI::enableAsyncSchedule(bool enable)
{
    UInt32 cmd = opRead32(kEHCIUSBCmd);
    if (enable)
        cmd |= kEHCIUSBCmdAsyncEnable;
    else
        cmd &= ~kEHCIUSBCmdAsyncEnable;
    opWrite32(kEHCIUSBCmd, cmd);

    for (UInt64 waited = 0; waited < 1000000; ehciPollStep(&waited)) {
        bool status = (opRead32(kEHCIUSBSts) & kEHCIUSBStsAsyncStatus) != 0;
        if (status == enable)
            return true;
    }
    return false;
}

bool AppleUSBEHCI::enablePeriodicSchedule(bool enable)
{
    UInt32 cmd = opRead32(kEHCIUSBCmd);
    if (enable)
        cmd |= kEHCIUSBCmdPeriodicEnable;
    else
        cmd &= ~kEHCIUSBCmdPeriodicEnable;
    opWrite32(kEHCIUSBCmd, cmd);

    for (UInt64 waited = 0; waited < 1000000; ehciPollStep(&waited)) {
        bool status = (opRead32(kEHCIUSBSts) & kEHCIUSBStsPeriodicStatus) != 0;
        if (status == enable)
            return true;
    }
    return false;
}

bool AppleUSBEHCI::runController(bool run)
{
    UInt32 cmd = opRead32(kEHCIUSBCmd);
    cmd &= ~(UInt32)0x0c;
    cmd |= kEHCIUSBCmdFrameListSize1024;
    if (run)
        cmd |= kEHCIUSBCmdRunStop;
    else
        cmd &= ~kEHCIUSBCmdRunStop;
    opWrite32(kEHCIUSBCmd, cmd);

    for (UInt64 waited = 0; waited < 1000000; ehciPollStep(&waited)) {
        bool halted = (opRead32(kEHCIUSBSts) & kEHCIUSBStsHalted) != 0;
        if (halted != run)
            return true;
    }
    return false;
}

EHCIGeneralTransferDescriptorSharedPtr AppleUSBEHCI::qTDAt(UInt32 index)
{
    if (!_qTDPool || index >= (kEHCIPageSize / kEHCIqTDStride))
        return NULL;
    return (EHCIGeneralTransferDescriptorSharedPtr)((UInt8 *)_qTDPool +
                                                    index * kEHCIqTDStride);
}

USBPhysicalAddress32 AppleUSBEHCI::qTDPhys(UInt32 index)
{
    return _qTDPoolPhys + index * kEHCIqTDStride;
}

void AppleUSBEHCI::setQTDBuffer(EHCIGeneralTransferDescriptorSharedPtr qtd,
                                USBPhysicalAddress32 phys, UInt32 length)
{
    UInt32 addr = phys;
    UInt32 end = addr + length;
    UInt32 page = (addr & 0xfffff000U) + 0x1000U;

    for (int i = 0; i < 5; i++) {
        qtd->bufferPtr[i] = 0;
        qtd->extBufferPtr[i] = 0;
    }

    if (!length)
        return;

    qtd->bufferPtr[0] = HostToUSBLong(addr);
    for (int i = 1; i < 5 && page < end; i++, page += 0x1000U)
        qtd->bufferPtr[i] = HostToUSBLong(page);
}

void AppleUSBEHCI::fillQTD(EHCIGeneralTransferDescriptorSharedPtr qtd,
                           USBPhysicalAddress32 next, UInt32 pid, UInt32 dataToggle,
                           USBPhysicalAddress32 buffer, UInt32 length,
                           bool interruptOnComplete)
{
    bzero(qtd, sizeof(*qtd));
    qtd->nextTD = HostToUSBLong(next ? next : kEHCIqTDTerminate);
    qtd->altTD = HostToUSBLong(kEHCIqTDTerminate);
    setQTDBuffer(qtd, buffer, length);

    UInt32 token = kEHCIqTDStatusActive | pid | (3U << kEHCIqTDCerrShift) |
                   ((length & 0x7fffU) << kEHCIqTDBytesShift);
    if (dataToggle)
        token |= kEHCIqTDDataToggle;
    if (interruptOnComplete)
        token |= kEHCIqTDIOC;
    qtd->flags = HostToUSBLong(token);
}

// every transfer reprograms the one async queue head, so callers take turns
namespace {
struct EHCITransferGuard {
    IOLock *lock;
    explicit EHCITransferGuard(IOLock *l) : lock(l) { if (lock) IOLockLock(lock); }
    ~EHCITransferGuard() { if (lock) IOLockUnlock(lock); }
};
}

IOReturn AppleUSBEHCI::waitForQTD(EHCIGeneralTransferDescriptorSharedPtr qtd,
                                  UInt32 timeoutMs)
{
    for (UInt64 waited = 0; _uimInitialized && waited < (UInt64)timeoutMs * 1000; ehciPollStep(&waited)) {
        UInt32 token = USBToHostLong(qtd->flags);
        if (!(token & kEHCIqTDStatusActive)) {
            if (token & kEHCIqTDStatusHalted)
                return kIOReturnIOError;
            return kIOReturnSuccess;
        }
    }
    return kIOReturnTimeout;
}

// the speed bits for a queue head, and the control-endpoint flag a full- or low-speed control endpoint needs
UInt32 AppleUSBEHCI::qhSpeedCaps(USBDeviceAddress address, bool control)
{
    switch (_addrSpeed[address & 0x7fU]) {
    case kUSBDeviceSpeedLow:
        return kEHCIQHEndpointSpeedLow | (control ? kEHCIQHControlEndpoint : 0);
    case kUSBDeviceSpeedFull:
        return kEHCIQHEndpointSpeedFull | (control ? kEHCIQHControlEndpoint : 0);
    default:
        return kEHCIQHEndpointSpeedHigh;
    }
}

// true for a full- or low-speed device, which is reached through a hub's transaction translator
bool AppleUSBEHCI::isSplit(USBDeviceAddress address)
{
    UInt8 speed = _addrSpeed[address & 0x7fU];
    return speed == kUSBDeviceSpeedLow || speed == kUSBDeviceSpeedFull;
}

// the mult field and, for a split device, its transaction translator
UInt32 AppleUSBEHCI::qhSplitCaps(USBDeviceAddress address)
{
    UInt32 caps = 1U << kEHCIQHMultShift;
    UInt8 a = address & 0x7fU;
    if (isSplit(a))
        caps |= ((UInt32)_addrTTHub[a] << kEHCIQHHubAddrShift) | ((UInt32)_addrTTPort[a] << kEHCIQHPortShift);
    return caps;
}

IOReturn AppleUSBEHCI::controlTransfer(USBDeviceAddress address, IOUSBDevRequest *request)
{
    UInt8 a = address & 0x7fU;
    IOReturn ret = submitControl(address, request);

    // a split given up half way stays in the translator, which then answers the next one with it. The hub
    // is told to drop it (USB 2.0 11.24.2.3)
    if (ret == kIOReturnTimeout && isSplit(a) && _addrTTHub[a]) {
        IOUSBDevRequest clear;
        bzero(&clear, sizeof(clear));
        clear.bmRequestType = 0x23;         // host to device, class, other
        clear.bRequest = 8;                 // CLEAR_TT_BUFFER
        clear.wValue = (UInt16)a << 4;      // endpoint 0, control
        clear.wIndex = _hubMultiTT[_addrTTHub[a]] ? _addrTTPort[a] : 1;
        (void)submitControl(_addrTTHub[a], &clear);
    }
    return ret;
}

IOReturn AppleUSBEHCI::submitControl(USBDeviceAddress address, IOUSBDevRequest *request)
{
    EHCITransferGuard guard(_transferLock);
    // checked under the lock: a request can wait here while the device is removed
    if ((address & 0x7fU) && _addrState[address & 0x7fU] == kEHCIAddrFree)
        return kIOReturnNoDevice;
    if (!_uimInitialized)       // halted for a restart or a power off
        return kIOReturnNoDevice;
    if (!_asyncQH || !_qTDPool || !request)
        return kIOReturnNotReady;
    if (request->wLength && !request->pData)
        return kIOReturnBadArgument;

    IOBufferMemoryDescriptor *setupMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, 8,
        0x00000000ffffffffULL);
    if (!setupMem || setupMem->prepare() != kIOReturnSuccess) {
        if (setupMem)
            setupMem->release();
        return kIOReturnNoMemory;
    }

    UInt8 *setup = (UInt8 *)setupMem->getBytesNoCopy();
    setup[0] = request->bmRequestType;
    setup[1] = request->bRequest;
    setup[2] = request->wValue & 0xff;
    setup[3] = request->wValue >> 8;
    setup[4] = request->wIndex & 0xff;
    setup[5] = request->wIndex >> 8;
    setup[6] = request->wLength & 0xff;
    setup[7] = request->wLength >> 8;

    IOBufferMemoryDescriptor *dataMem = NULL;
    UInt8 *data = NULL;
    UInt32 dataLength = request->wLength;
    bool dataIn = (request->bmRequestType & 0x80) != 0;

    if (dataLength) {
        dataMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
            dataLength, 0x00000000ffffffffULL);
        if (!dataMem || dataMem->prepare() != kIOReturnSuccess) {
            if (dataMem)
                dataMem->release();
            setupMem->complete();
            setupMem->release();
            return kIOReturnNoMemory;
        }
        data = (UInt8 *)dataMem->getBytesNoCopy();
        if (dataIn)
            bzero(data, dataLength);
        else
            bcopy(request->pData, data, dataLength);
    }

    EHCIGeneralTransferDescriptorSharedPtr setupTD = qTDAt(0);
    EHCIGeneralTransferDescriptorSharedPtr dataTD = qTDAt(1);
    EHCIGeneralTransferDescriptorSharedPtr statusTD = qTDAt(2);
    USBPhysicalAddress32 setupTDPhys = qTDPhys(0);
    USBPhysicalAddress32 dataTDPhys = qTDPhys(1);
    USBPhysicalAddress32 statusTDPhys = qTDPhys(2);

    usbDMASync(setupMem, _dmaCoherent);
    usbDMASync(dataMem, _dmaCoherent);
    fillQTD(setupTD, dataLength ? dataTDPhys : statusTDPhys, kEHCIqTDPIDSetup, 0,
            (USBPhysicalAddress32)setupMem->getPhysicalAddress(), 8, false);
    if (dataLength) {
        fillQTD(dataTD, statusTDPhys, dataIn ? kEHCIqTDPIDIn : kEHCIqTDPIDOut, 1,
                (USBPhysicalAddress32)dataMem->getPhysicalAddress(), dataLength, false);
    } else {
        bzero(dataTD, sizeof(*dataTD));
    }
    fillQTD(statusTD, 0, dataIn ? kEHCIqTDPIDOut : kEHCIqTDPIDIn, 1, 0, 0, true);

    UInt32 maxPacket0 = _addrMaxPacket[address & 0x7fU] ? _addrMaxPacket[address & 0x7fU] : 64U;
    _asyncQH->endpointCaps = HostToUSBLong(kEHCIQHHead | kEHCIQHDTC |
                                           qhSpeedCaps(address, true) |
                                           ((UInt32)address & 0x7fU) |
                                           (maxPacket0 << kEHCIQHMaxPacketShift));
    /*
     * Mult must be non-zero: EHCI 3.6.2 defines a value of zero as "do not
     * execute transactions for this queue head", so leaving it clear lets the
     * controller retire whatever qTD is already in the overlay and then stall
     * before it ever advances to the next one.
     */
    _asyncQH->endpointSplitCaps = HostToUSBLong(qhSplitCaps(address));
    _asyncQH->currentqTDPtr = 0;
    _asyncQH->nextqTDPtr = HostToUSBLong(setupTDPhys);
    _asyncQH->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = 0;
    for (int i = 0; i < 5; i++) {
        _asyncQH->bufferPtr[i] = 0;
        _asyncQH->extBufferPtr[i] = 0;
    }

    if (!runController(true)) {
        EHCI_Error("control transfer: controller failed to run");
        request->wLenDone = 0;
        if (dataMem) {
            dataMem->complete();
            dataMem->release();
        }
        setupMem->complete();
        setupMem->release();
        return kIOReturnTimeout;
    }
    opWrite32(kEHCIConfigFlag, 1);

    IOReturn ret = enableAsyncSchedule(true) ? waitForQTD(statusTD, 1000)
                                             : kIOReturnTimeout;
    enableAsyncSchedule(false);

    UInt32 setupToken = USBToHostLong(setupTD->flags);
    UInt32 dataToken = dataLength ? USBToHostLong(dataTD->flags) : 0;
    UInt32 statusToken = USBToHostLong(statusTD->flags);
    if (ret == kIOReturnSuccess &&
        ((setupToken | dataToken | statusToken) & kEHCIqTDStatusHalted))
        ret = kIOReturnIOError;

    request->wLenDone = 0;
    if (ret == kIOReturnSuccess && dataLength) {
        UInt32 remaining = (dataToken & kEHCIqTDBytesMask) >> kEHCIqTDBytesShift;
        request->wLenDone = dataLength - remaining;
        if (dataIn && request->wLenDone) {
            usbDMASync(dataMem, _dmaCoherent);
            bcopy(data, request->pData, request->wLenDone);
        }
    } else if (ret == kIOReturnSuccess) {
        request->wLenDone = 0;
    }

    // the enum thread polls every hub port with GET_PORT_STATUS, so successful ones stay quiet
    if (ret != kIOReturnSuccess || request->bmRequestType != 0xA3 || request->bRequest != kUSBRqGetStatus)
        EHCI_Log("control addr=%u req=%u type=%02x len=%u ret=%08x done=%u td=%08x/%08x/%08x",
                 address, request->bRequest, request->bmRequestType, request->wLength,
                 ret, request->wLenDone, setupToken, dataToken, statusToken);

    _asyncQH->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);

    if (dataMem) {
        dataMem->complete();
        dataMem->release();
    }
    setupMem->complete();
    setupMem->release();
    return ret;
}

UInt8 *AppleUSBEHCI::inToggle(const EHCIInSlot *slot)
{
    return slot->bulk ? &_bulkDataToggle[slot->address][slot->endpoint][0]
                      : &_intrDataToggle[slot->address][slot->endpoint];
}

// Hands the read to the controller. Called with _inLock held, the queue head is halted or at its end
bool AppleUSBEHCI::armIn(EHCIInSlot *slot)
{
    if (slot->mem && slot->mem->getCapacity() < slot->length) {
        slot->mem->complete();
        OSSafeReleaseNULL(slot->mem);
    }
    if (!slot->mem) {
        slot->mem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
            round_page(slot->length), 0x00000000fffff000ULL);
        if (!slot->mem)
            return false;
        if (slot->mem->prepare() != kIOReturnSuccess) {
            OSSafeReleaseNULL(slot->mem);
            return false;
        }
    }
    usbDMASync(slot->mem, _dmaCoherent);

    // A split starts in one microframe and is collected in the second to fourth after it. The slots take
    // turns, so that a translator is not handed all its reads at once
    UInt32 index = (UInt32)(slot - _inSlots), masks;
    if (isSplit(slot->address))
        masks = (0x01U << (index & 3)) | ((0x1cU << (index & 3)) << kEHCIQHCMaskShift);
    else
        masks = slot->bulk ? 0xffU : 0x01U << (index & 7);

    // a queue head at its end is still looked at, halted it is left alone while it is written
    EHCIQueueHeadSharedPtr qh = slot->qh;
    qh->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);
    usbDMAWriteBarrier();
    fillQTD(slot->td, 0, kEHCIqTDPIDIn, *inToggle(slot), (USBPhysicalAddress32)slot->mem->getPhysicalAddress(),
            slot->length, true);
    // the toggle comes from the qTD: with DTC clear every read would expect DATA0, and the controller
    // acknowledges and drops the DATA1 packets, so every second report of a real device was lost
    qh->endpointCaps = HostToUSBLong((UInt32)slot->address | kEHCIQHDTC | ((UInt32)slot->endpoint << 8) |
                                     qhSpeedCaps(slot->address, false) |
                                     ((UInt32)slot->maxPacket << kEHCIQHMaxPacketShift));
    qh->endpointSplitCaps = HostToUSBLong(qhSplitCaps(slot->address) | masks);
    qh->currentqTDPtr = 0;
    qh->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    for (int i = 0; i < 5; i++) {
        qh->bufferPtr[i] = 0;
        qh->extBufferPtr[i] = 0;
    }
    qh->nextqTDPtr = HostToUSBLong(slot->tdPhys);
    // last, from here on the controller owns the queue head
    usbDMAWriteBarrier();
    qh->qTDFlags = 0;
    usbDMAWriteBarrier();
    slot->state = kEHCIInSlotArmed;
    return true;
}

// The next read of an endpoint, once the one before it is done. Called with _inLock held
void AppleUSBEHCI::armNextIn(UInt8 address, UInt8 endpoint, bool bulk)
{
    EHCIInSlot *first = NULL;
    for (UInt32 i = 0; i < kEHCIInSlots; i++) {
        EHCIInSlot *slot = &_inSlots[i];
        if (slot->state == kEHCIInSlotFree || slot->address != address || slot->endpoint != endpoint ||
            slot->bulk != bulk)
            continue;
        if (slot->state == kEHCIInSlotArmed)
            return;
        if (!slot->aborted && (!first || (SInt32)(slot->order - first->order) < 0))
            first = slot;
    }
    if (first && !armIn(first))
        first->aborted = true;
}

// Takes a read back from the controller, which may be in the middle of it. It then writes its own copy
// back over the halt, so halt until that sticks across a frame, only then is the buffer ours again
void AppleUSBEHCI::stopIn(EHCIInSlot *slot)
{
    for (int i = 0; i < 10; i++) {
        slot->qh->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
        slot->qh->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);
        usbDMAWriteBarrier();
        IOSleep(2);
        if (!(USBToHostLong(slot->qh->qTDFlags) & kEHCIqTDStatusActive))
            break;
    }
}

// Ends a read that has its data, failed, was aborted or lost its device, and starts the next one of the
// endpoint. False while it is still waiting. Called with _inLock held
bool AppleUSBEHCI::finishIn(EHCIInSlot *slot, IOReturn *ret, UInt32 *moved)
{
    bool gone = !_uimInitialized || _addrState[slot->address] == kEHCIAddrFree;

    *moved = 0;
    if (slot->state == kEHCIInSlotArmed) {
        UInt32 token = USBToHostLong(slot->td->flags);
        UInt32 toggle = USBToHostLong(slot->qh->qTDFlags);
        if (token & kEHCIqTDStatusActive) {
            if (!gone && !slot->aborted)
                return false;
            stopIn(slot);
            token = USBToHostLong(slot->td->flags);
            toggle = token;
        }
        if (token & kEHCIqTDStatusActive) {
            *ret = gone ? kIOReturnNoDevice : kIOReturnAborted;
        } else if (token & kEHCIqTDStatusHalted) {
            // babble, a buffer or a transaction error is a bad packet, a halt without one is a stall and
            // lasts until the reader clears it
            *ret = gone ? kIOReturnNoDevice : (token & 0x38U) ? kIOReturnIOError : kIOUSBPipeStalled;
        } else {
            // the queue head holds the toggle of the packet after the last
            *inToggle(slot) = (toggle & kEHCIqTDDataToggle) ? 1 : 0;
            *moved = slot->length - ((token & kEHCIqTDBytesMask) >> kEHCIqTDBytesShift);
            if (*moved) {
                usbDMASync(slot->mem, _dmaCoherent);
                slot->buffer->writeBytes(0, slot->mem->getBytesNoCopy(), *moved);
            }
            *ret = kIOReturnSuccess;
        }
    } else if (gone || slot->aborted) {
        *ret = gone ? kIOReturnNoDevice : kIOReturnAborted;
    } else {
        return false;
    }

    OSSafeReleaseNULL(slot->buffer);
    slot->state = kEHCIInSlotFree;
    armNextIn(slot->address, slot->endpoint, slot->bulk);
    return true;
}

IOReturn AppleUSBEHCI::submitIn(IOMemoryDescriptor *buffer, USBDeviceAddress address, Endpoint *endpoint,
                                UInt32 length, IOUSBCompletion *completion, EHCIInSlot **out)
{
    if (!buffer || !length || length > kEHCIInSlotMaxLength || length > buffer->getLength())
        return kIOReturnBadArgument;

    EHCITransferGuard guard(_inLock);
    UInt8 a = address & 0x7fU;
    if (!_uimInitialized || _addrState[a] == kEHCIAddrFree)
        return kIOReturnNoDevice;

    EHCIInSlot *slot = NULL;
    for (UInt32 i = 0; i < kEHCIInSlots && !slot; i++) {
        if (_inSlots[i].state == kEHCIInSlotFree)
            slot = &_inSlots[i];
    }
    if (!slot) {
        EHCI_Error("no queue head left for a read of device %u endpoint %u", a, endpoint->number);
        return kIOReturnNoResources;
    }
    slot->address = a;
    slot->endpoint = endpoint->number & 0x0fU;
    slot->bulk = endpoint->transferType == kUSBBulk;
    slot->maxPacket = endpoint->maxPacketSize ? endpoint->maxPacketSize & 0x7ffU : 8;
    slot->length = length;
    slot->order = _inOrder++;
    slot->aborted = false;
    slot->async = completion != NULL;
    if (completion)
        slot->completion = *completion;
    slot->buffer = buffer;
    buffer->retain();
    slot->state = kEHCIInSlotWaiting;
    armNextIn(slot->address, slot->endpoint, slot->bulk);
    if (slot->state == kEHCIInSlotWaiting && slot->aborted) {
        OSSafeReleaseNULL(slot->buffer);
        slot->state = kEHCIInSlotFree;
        return kIOReturnNoMemory;
    }
    if (out)
        *out = slot;
    if (completion)
        IOLockWakeup(_inLock, &_inOrder, true);
    return kIOReturnSuccess;
}

// how long to sleep between looks at a read: short while the device is talking, longer once it is quiet
static inline UInt32 ehciIdleSleep(UInt32 looks)
{
    return looks < 500 ? 1 : 4;
}

// Waits for the next report, however long that takes, or for an abort
IOReturn AppleUSBEHCI::readIn(IOMemoryDescriptor *buffer, USBDeviceAddress address, Endpoint *endpoint,
                              UInt32 length, UInt32 *moved)
{
    EHCIInSlot *slot = NULL;
    *moved = 0;
    IOReturn ret = submitIn(buffer, address, endpoint, length, NULL, &slot);
    if (ret != kIOReturnSuccess)
        return ret;
    for (UInt32 looks = 0; ; looks++) {
        IOLockLock(_inLock);
        bool done = finishIn(slot, &ret, moved);
        IOLockUnlock(_inLock);
        if (done)
            return ret;
        IOSleep(ehciIdleSleep(looks));
    }
}

void AppleUSBEHCI::inThreadEntry(void *arg, wait_result_t)
{
    AppleUSBEHCI *self = (AppleUSBEHCI *)arg;
    self->inThreadLoop();
    self->release();
    thread_terminate(current_thread());
}

// Completes the reads submitted with a completion. It runs here and not inside Read(), so a driver can
// start its next read from it
void AppleUSBEHCI::inThreadLoop(void)
{
    UInt32 looks = 0;
    IOLockLock(_inLock);
    for (;;) {
        bool waiting = false, finished = false;
        for (UInt32 i = 0; i < kEHCIInSlots; i++) {
            EHCIInSlot *slot = &_inSlots[i];
            if (slot->state == kEHCIInSlotFree || !slot->async)
                continue;
            IOUSBCompletion done = slot->completion;
            UInt32 length = slot->length, moved = 0;
            IOReturn ret = kIOReturnSuccess;
            if (!finishIn(slot, &ret, &moved)) {
                waiting = true;
                continue;
            }
            finished = true;
            IOLockUnlock(_inLock);
            (*done.action)(done.target, done.parameter, ret, length - moved);
            IOLockLock(_inLock);
        }
        if (finished) {
            looks = 0;
        } else if (waiting) {
            IOLockUnlock(_inLock);
            IOSleep(ehciIdleSleep(looks++));
            IOLockLock(_inLock);
        } else if (_uimInitialized) {
            looks = 0;
            uint64_t deadline;
            clock_interval_to_deadline(500, kMillisecondScale, &deadline);
            IOLockSleepDeadline(_inLock, &_inOrder, deadline, THREAD_UNINT);
        } else {
            break;
        }
    }
    _inThreadRunning = false;
    IOLockUnlock(_inLock);
}

IOReturn AppleUSBEHCI::Read(IOMemoryDescriptor *buffer, USBDeviceAddress address, Endpoint *endpoint,
                            IOUSBCompletion *completion)
{
    return Read(buffer, address, endpoint, completion, 0, 0, buffer ? buffer->getLength() : 0);
}

IOReturn AppleUSBEHCI::Read(IOMemoryDescriptor *buffer, USBDeviceAddress address, Endpoint *endpoint,
                            IOUSBCompletion *completion, UInt32 noDataTimeout, UInt32 completionTimeout,
                            IOByteCount reqCount)
{
    bool async = completion && completion->action && completion->action != &IOUSBSyncCompletion;
    if (!buffer || !endpoint)
        return kIOReturnBadArgument;
    if (!reqCount)
        reqCount = buffer->getLength();

    bool interrupt = endpoint->transferType == kUSBInterrupt;
    // a bulk read without a limit is out until the device has something, it can't hold up the bus for that
    bool idle = async && endpoint->transferType == kUSBBulk && !noDataTimeout && !completionTimeout;
    if ((!interrupt && !idle) || reqCount > kEHCIInSlotMaxLength)
        // not the overload with the time limits, which only calls this class's Read() again
        return super::Read(buffer, address, endpoint, completion);
    if (async)
        return submitIn(buffer, address, endpoint, (UInt32)reqCount, completion, NULL);

    UInt32 moved = 0;
    IOReturn ret = readIn(buffer, address, endpoint, (UInt32)reqCount, &moved);
    // sync callers get the length through the marker's parameter
    if (completion && completion->parameter)
        *(IOByteCount *)completion->parameter = moved;
    return ret;
}

#define kEHCIBulkBytesPerTD 16384U

// The qTD pool is one page of 32-byte-aligned slots, so this is how many
// transfers can be queued at once.
static const UInt32 kEHCIBulkMaxTDs = kEHCIPageSize / kEHCIqTDStride;
IOReturn AppleUSBEHCI::waitForBulkChain(const UInt32 *tdIndex, const UInt32 *tdLength,
                                        UInt32 count, UInt32 timeoutMs, UInt32 *movedOut)
{
    if (movedOut)
        *movedOut = 0;

    for (UInt64 waited = 0; _uimInitialized && waited < (UInt64)timeoutMs * 1000; ehciPollStep(&waited)) {
        UInt32 moved = 0;
        bool halted = false;
        bool done = false;
        bool shortPacket = false;

        if (USBToHostLong(_asyncQH->qTDFlags) & kEHCIqTDStatusHalted) {
            for (UInt32 i = 0; i < count; i++) {
                UInt32 tok = USBToHostLong(qTDAt(tdIndex[i])->flags);
                if (tok & kEHCIqTDStatusActive) {
                    break;
                }
                moved += tdLength[i] -
                    ((tok & kEHCIqTDBytesMask) >> kEHCIqTDBytesShift);
            }
            if (movedOut) {
                *movedOut = moved;
            }
            return kIOUSBPipeStalled;
        }

        for (UInt32 i = 0; i < count; i++) {
            EHCIGeneralTransferDescriptorSharedPtr td = qTDAt(tdIndex[i]);
            UInt32 token = USBToHostLong(td->flags);

            if (token & kEHCIqTDStatusActive) {
                // Everything ahead of this qTD is untouched, so a short packet
                // on the qTD just behind it is what stopped the queue.
                done = shortPacket;
                break;
            }

            UInt32 remaining = (token & kEHCIqTDBytesMask) >> kEHCIqTDBytesShift;
            moved += tdLength[i] - remaining;

            if (token & kEHCIqTDStatusHalted) {
                halted = true;
                done = true;
                break;
            }
            if (remaining)
                shortPacket = true;
            if (i == count - 1)
                done = true;
        }

        if (done) {
            if (movedOut)
                *movedOut = moved;
            return halted ? kIOUSBPipeStalled : kIOReturnSuccess;
        }
    }
    return kIOReturnTimeout;
}

// the client's pages go straight into the qTDs: no bounce copy, no contiguous allocation.
// _bulkDMA is set up on the caller's buffer and stays so until the transfer is done
bool AppleUSBEHCI::buildDirectChain(IOMemoryDescriptor *buffer, UInt32 length, UInt32 maxPacket,
                                    bool isWrite, UInt32 *tdIndex, UInt32 *tdLength, UInt32 *tdCount)
{
    struct Seg { UInt32 addr, len; };
    enum { kMaxSegs = 288 };
    Seg segs[kMaxSegs];
    UInt32 nseg = 0;

    if (!_bulkDMA) {
        _bulkDMA = IODMACommand::withSpecification(kIODMACommandOutputHost32, 32, 0,
                                                   IODMACommand::kMapped);
        if (!_bulkDMA)
            return false;
    }
    // completing the command copies the prepared range back from its bounce pages: prepare only the bytes
    // asked for, and start a read from the caller's own, so past a short packet the buffer stays as it was
    if (_bulkDMA->setMemoryDescriptor(buffer, false) != kIOReturnSuccess)
        return false;
    if (_bulkDMA->prepare(0, length) != kIOReturnSuccess) {
        _bulkDMA->clearMemoryDescriptor(true);
        return false;
    }
    if (!isWrite && _bulkDMA->synchronize(kIODirectionOut) != kIOReturnSuccess) {
        _bulkDMA->complete(true, false);
        _bulkDMA->clearMemoryDescriptor(true);
        return false;
    }

    UInt64 off = 0;
    while (off < length) {
        IODMACommand::Segment32 seg;
        UInt32 n = 1;
        if (_bulkDMA->gen32IOVMSegments(&off, &seg, &n) != kIOReturnSuccess || n != 1 ||
            !seg.fLength || nseg == kMaxSegs) {
            _bulkDMA->clearMemoryDescriptor(true);
            return false;
        }
        // neighbours that touch are one run
        if (nseg && segs[nseg - 1].addr + segs[nseg - 1].len == seg.fIOVMAddr &&
            (UInt64)segs[nseg - 1].len + seg.fLength < 0x10000000ULL) {
            segs[nseg - 1].len += (UInt32)seg.fLength;
        } else {
            segs[nseg].addr = (UInt32)seg.fIOVMAddr;
            segs[nseg].len = (UInt32)seg.fLength;
            nseg++;
        }
    }

    // a qTD holds five page pointers: the first may start anywhere in its page, a later one must
    // start on a page boundary. A qTD that is not the last must end on a packet boundary.
    UInt32 si = 0, so = 0, remaining = length, n = 0;
    while (remaining) {
        if (n == kEHCIBulkMaxTDs)
            goto fail;
        UInt32 ptr[5], np = 0, bytes = 0;
        UInt32 ci = si, co = so;
        while (ci < nseg && np < 5) {
            UInt32 a = segs[ci].addr + co;
            UInt32 l = segs[ci].len - co;
            UInt32 inPage = 0x1000U - (a & 0xfffU);
            if (np && (a & 0xfffU))
                break;
            if (l > inPage)
                l = inPage;
            ptr[np++] = a;
            bytes += l;
            co += l;
            if (co == segs[ci].len) { ci++; co = 0; }
            if (l < inPage)
                break;
        }
        if (bytes > remaining)
            bytes = remaining;
        if (bytes < remaining && (bytes % maxPacket)) {
            bytes -= bytes % maxPacket;
            if (!bytes)
                goto fail;
        }
        // advance the cursor by exactly bytes
        {
            UInt32 left = bytes;
            while (left) {
                UInt32 avail = segs[si].len - so;
                UInt32 take = left < avail ? left : avail;
                so += take;
                left -= take;
                if (so == segs[si].len) { si++; so = 0; }
            }
        }
        {
            bool last = (bytes == remaining);
            EHCIGeneralTransferDescriptorSharedPtr qtd = qTDAt(n);
            bzero(qtd, sizeof(*qtd));
            qtd->nextTD = HostToUSBLong(last ? kEHCIqTDTerminate : qTDPhys(n + 1));
            qtd->altTD = HostToUSBLong(kEHCIqTDTerminate);
            UInt32 pages = ((ptr[0] & 0xfffU) + bytes + 0xfffU) >> 12;
            for (UInt32 p = 0; p < pages && p < 5; p++)
                qtd->bufferPtr[p] = HostToUSBLong(ptr[p]);
            qtd->flags = HostToUSBLong(kEHCIqTDStatusActive |
                                       (isWrite ? kEHCIqTDPIDOut : kEHCIqTDPIDIn) |
                                       (3U << kEHCIqTDCerrShift) |
                                       ((bytes & 0x7fffU) << kEHCIqTDBytesShift) |
                                       (last ? kEHCIqTDIOC : 0));
            tdIndex[n] = n;
            tdLength[n] = bytes;
            n++;
            remaining -= bytes;
        }
    }
    *tdCount = n;
    return true;

fail:
    _bulkDMA->clearMemoryDescriptor(true);
    return false;
}

IOReturn AppleUSBEHCI::bulkTransfer(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                                    Endpoint *endpoint, bool isWrite)
{
    EHCITransferGuard guard(_transferLock);
    // checked under the lock: a request can wait here while the device is removed
    if ((address & 0x7fU) && _addrState[address & 0x7fU] == kEHCIAddrFree)
        return kIOReturnNoDevice;
    if (!_uimInitialized)       // halted for a restart or a power off
        return kIOReturnNoDevice;
    if (!_asyncQH || !_qTDPool || !buffer || !endpoint)
        return kIOReturnBadArgument;
    if (endpoint->transferType != kUSBBulk)
        return kIOReturnUnsupported;

    UInt32 length = (UInt32)buffer->getLength();
    if (!length)
        return kIOReturnBadArgument;

    UInt32 maxPacket = endpoint->maxPacketSize ? endpoint->maxPacketSize : 512;
    UInt32 tdIndex[kEHCIBulkMaxTDs];
    UInt32 tdLength[kEHCIBulkMaxTDs];
    UInt32 tdCount = 0;
    IOBufferMemoryDescriptor *dataMem = NULL;
    UInt8 *data = NULL;
    UInt8 epNum = endpoint->number & 0x0fU;
    UInt8 dirIndex = isWrite ? 1 : 0;
    UInt8 toggle = _bulkDataToggle[address & 0x7fU][epNum][dirIndex];

    // coherent controllers read and write the client's pages in place, the rest bounce
    bool direct = _dmaCoherent &&
                  buildDirectChain(buffer, length, maxPacket, isWrite, tdIndex, tdLength, &tdCount);
    if (!direct) {
        tdCount = (length + kEHCIBulkBytesPerTD - 1) / kEHCIBulkBytesPerTD;
        if (tdCount > kEHCIBulkMaxTDs)
            return kIOReturnNoResources;

        dataMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, length,
            0x00000000ffffffffULL);
        if (!dataMem || dataMem->prepare() != kIOReturnSuccess) {
            if (dataMem)
                dataMem->release();
            return kIOReturnNoMemory;
        }

        data = (UInt8 *)dataMem->getBytesNoCopy();
        if (isWrite)
            buffer->readBytes(0, data, length);
        else
            bzero(data, length);
        usbDMASync(dataMem, _dmaCoherent);

        USBPhysicalAddress32 dataPhys = (USBPhysicalAddress32)dataMem->getPhysicalAddress();
        UInt32 offset = 0;

        for (UInt32 i = 0; i < tdCount; i++) {
            UInt32 chunk = length - offset;
            if (chunk > kEHCIBulkBytesPerTD)
                chunk = kEHCIBulkBytesPerTD;

            tdIndex[i] = i;
            tdLength[i] = chunk;

            bool last = (i == tdCount - 1);
            // The data toggle is left to the queue head (DTC=0 below), so the value
            // handed to fillQTD here is ignored by the controller.
            fillQTD(qTDAt(i), last ? 0 : qTDPhys(i + 1),
                    isWrite ? kEHCIqTDPIDOut : kEHCIqTDPIDIn, 0,
                    dataPhys + offset, chunk, last);
            offset += chunk;
        }
    }

    /*
     * DTC is deliberately not set: with it clear the queue head owns the data
     * toggle, so it carries correctly across every qTD of this transfer and is
     * read back below to seed the next one. Mult must be non-zero or the
     * controller will not issue any transactions for the queue head.
     */
    _asyncQH->endpointCaps = HostToUSBLong(kEHCIQHHead |
                                           qhSpeedCaps(address, false) |
                                           ((UInt32)address & 0x7fU) |
                                           ((UInt32)epNum << 8) |
                                           (maxPacket << kEHCIQHMaxPacketShift));
    _asyncQH->endpointSplitCaps = HostToUSBLong(qhSplitCaps(address));
    _asyncQH->currentqTDPtr = 0;
    _asyncQH->nextqTDPtr = HostToUSBLong(qTDPhys(0));
    _asyncQH->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = HostToUSBLong(toggle ? kEHCIqTDDataToggle : 0);
    for (int i = 0; i < 5; i++) {
        _asyncQH->bufferPtr[i] = 0;
        _asyncQH->extBufferPtr[i] = 0;
    }
    usbDMAWriteBarrier();

    if (!runController(true)) {
        EHCI_Error("bulk transfer: controller failed to run");
        if (direct) {
            _bulkDMA->clearMemoryDescriptor(true);
        } else {
            dataMem->complete();
            dataMem->release();
        }
        return kIOReturnTimeout;
    }
    opWrite32(kEHCIConfigFlag, 1);

    UInt32 moved = 0;
    // slow sticks NAK or PING for seconds while they program flash, aborting mid-command desyncs them
    // a read has nothing to program, a stick silent for this long is stuck and gets its reset recovery
    UInt32 timeoutMs = (isWrite || length <= 13 ? 20000 : 8000) + length / 64;
    IOReturn ret = enableAsyncSchedule(true)
                       ? waitForBulkChain(tdIndex, tdLength, tdCount, timeoutMs, &moved)
                       : kIOReturnTimeout;
    enableAsyncSchedule(false);

    if (ret == kIOReturnSuccess) {
        _bulkDataToggle[address & 0x7fU][epNum][dirIndex] =
            (USBToHostLong(_asyncQH->qTDFlags) & kEHCIqTDDataToggle) ? 1 : 0;
        if (!direct && !isWrite && moved) {
            usbDMASync(dataMem, _dmaCoherent);
            buffer->writeBytes(0, data, moved);
        }
        if (_bulkTrace)
            EHCI_Log("bulk ok addr=%u ep=%u %s len=%u moved=%u toggle=%u->%u",
                     address, epNum, isWrite ? "OUT" : "IN", length, moved, toggle,
                     _bulkDataToggle[address & 0x7fU][epNum][dirIndex]);
    } else if (ret == kIOUSBPipeStalled) {
        _bulkDataToggle[address & 0x7fU][epNum][dirIndex] = 0;
        EHCI_Error("bulk STALL addr=%u ep=%u %s len=%u moved=%u qhFlags=%08x",
                 address, epNum, isWrite ? "OUT" : "IN", length, moved,
                 USBToHostLong(_asyncQH->qTDFlags));
    } else if (ret == kIOReturnTimeout) {
        UInt32 qhFlags = USBToHostLong(_asyncQH->qTDFlags);
        UInt32 td0     = USBToHostLong(qTDAt(0)->flags);
        EHCI_Error("bulk timeout addr=%u ep=%u %s len=%u maxpkt=%u toggle=%u "
                 "qhFlags=%08x td0=%08x qhCaps=%08x cur=%08x td0phys=%08x sts=%08x",
                 address, epNum, isWrite ? "OUT" : "IN", length,
                 (unsigned)maxPacket, toggle, qhFlags, td0,
                 USBToHostLong(_asyncQH->endpointCaps),
                 USBToHostLong(_asyncQH->currentqTDPtr), qTDPhys(0), opRead32(kEHCIUSBSts));
        // packets already sent moved the device's toggle, keep ours in step
        _bulkDataToggle[address & 0x7fU][epNum][dirIndex] = (qhFlags & kEHCIqTDDataToggle) ? 1 : 0;
        ret = kIOUSBTransactionTimeout;
    }

    _asyncQH->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);

    if (direct) {
        _bulkDMA->clearMemoryDescriptor(true);
    } else {
        dataMem->complete();
        dataMem->release();
    }
    return ret;
}

UInt32 AppleUSBEHCI::portRead32(UInt32 port)
{
    return opRead32(kEHCIPortSCBase + (port - 1) * 4);
}

void AppleUSBEHCI::portWrite32(UInt32 port, UInt32 value)
{
    opWrite32(kEHCIPortSCBase + (port - 1) * 4, value);
}

// USB 2.0 chapter 11 hub class: descriptor type, port features and the
// wPortStatus and wPortChange bits we act on.
enum {
    kUSBHubDescriptorType         = 0x29,
    kUSBHubClassCode              = 0x09,

    kUSBHubPortFeatureReset       = 4,
    kUSBHubPortFeaturePower       = 8,
    kUSBHubPortFeatureCConnection = 16,
    kUSBHubPortFeatureCEnable     = 17,
    kUSBHubPortFeatureCSuspend    = 18,
    kUSBHubPortFeatureCOverCurrent = 19,
    kUSBHubPortFeatureCReset      = 20,

    kUSBHubPortStatusConnection   = 0x0001,
    kUSBHubPortStatusEnable       = 0x0002,
    kUSBHubPortStatusOverCurrent  = 0x0008,
    kUSBHubPortStatusPower        = 0x0100,
    kUSBHubPortStatusLowSpeed     = 0x0200,
    kUSBHubPortStatusHighSpeed    = 0x0400,

    kUSBHubPortChangeConnection   = 0x0001,
    kUSBHubPortChangeEnable       = 0x0002,
    kUSBHubPortChangeSuspend      = 0x0004,
    kUSBHubPortChangeOverCurrent  = 0x0008,
    kUSBHubPortChangeReset        = 0x0010,
};

// how often a hub port whose device fails to enumerate is retried before waiting for a new connect
#define kEHCIHubPortRetries 3

void AppleUSBEHCI::enumThreadEntry(void *arg, wait_result_t)
{
    ((AppleUSBEHCI *)arg)->enumThreadLoop();
    thread_terminate(current_thread());
}

void AppleUSBEHCI::enumThreadLoop(void)
{
    IOSleep(300);
    while (_enumRunning) {
        for (UInt32 port = 1; port <= _rootHubPorts && port < 16; port++) {
            UInt32 status = portRead32(port);
            if (status & kEHCIPortSCChangeMask)
                portWrite32(port, status);

            bool connected = (status & kEHCIPortSCConnect) != 0;
            if (connected && !_portAddress[port]) {
                enumeratePort(port);
            } else if (!connected && _portAddress[port]) {
                EHCI_Error("port %u disconnect", port);
                UInt8 a = _portAddress[port];
                _portAddress[port] = 0;
                removeDevice(a);
            }
        }

        // Nothing else watches the ports of an external hub, so every hub found is polled
        // here at the root-port cadence. Hubs set up during this pass are picked up next time
        for (UInt32 a = 1; a < 128 && _enumRunning; a++) {
            if (_addrState[a] == kEHCIAddrLive && _hubPortCount[a])
                pollHubPorts((USBDeviceAddress)a);
        }
        IOSleep(256);
    }
}

void AppleUSBEHCI::enumeratePort(UInt32 port)
{
    UInt32 status = portRead32(port);
    if (!(status & kEHCIPortSCConnect))
        return;

    if (!(status & kEHCIPortSCPower))
        portWrite32(port, (status & ~kEHCIPortSCChangeMask) | kEHCIPortSCPower);

    portWrite32(port, (portRead32(port) & ~kEHCIPortSCChangeMask) | kEHCIPortSCReset);
    IOSleep(60);
    portWrite32(port, portRead32(port) & ~(UInt32)(kEHCIPortSCReset | kEHCIPortSCChangeMask));
    IOSleep(20);

    status = portRead32(port);
    if (!(status & kEHCIPortSCConnect)) {
        EHCI_Log("port %u disconnected during reset", port);
        return;
    }
    if (!(status & kEHCIPortSCEnabled)) {
        EHCI_Log("port %u not high-speed after reset, handing to companion status=%08x",
                 port, status);
        portWrite32(port, (status & ~kEHCIPortSCChangeMask) | kEHCIPortSCOwner);
        return;
    }

    _addrSpeed[0] = kUSBDeviceSpeedHigh;
    _addrTTHub[0] = 0;
    _addrTTPort[0] = 0;
    UInt8 devClass = 0;
    IOUSBDevice *dev = addressAndPublishDevice("port", port, 0, &devClass);
    if (!dev)
        return;

    _portAddress[port] = (UInt8)dev->GetAddress();

    // Intel PCH root ports all hang off an internal rate-matching hub, so on
    // that hardware this recursion is the only way anything else is seen.
    if (devClass == kUSBHubClassCode)
        enumerateHub(dev->GetAddress());
}

IOReturn AppleUSBEHCI::hubPortRequest(USBDeviceAddress hubAddr, UInt8 request, UInt16 feature,
                                      UInt8 port)
{
    IOUSBDevRequest req;
    bzero(&req, sizeof(req));
    req.bmRequestType = 0x23;                 /* host-to-device, class, other */
    req.bRequest = request;
    req.wValue = feature;
    req.wIndex = port;
    return controlTransfer(hubAddr, &req);
}

bool AppleUSBEHCI::hubPortStatus(USBDeviceAddress hubAddr, UInt8 port, UInt16 *status,
                                 UInt16 *change)
{
    UInt8 st[4];
    IOUSBDevRequest req;
    bzero(st, sizeof(st));
    bzero(&req, sizeof(req));
    req.bmRequestType = 0xA3;                 /* device-to-host, class, other */
    req.bRequest = kUSBRqGetStatus;
    req.wValue = 0;
    req.wIndex = port;
    req.wLength = sizeof(st);
    req.pData = st;
    if (controlTransfer(hubAddr, &req) != kIOReturnSuccess || req.wLenDone < 4)
        return false;
    *status = (UInt16)(st[0] | (st[1] << 8));
    if (change)
        *change = (UInt16)(st[2] | (st[3] << 8));
    return true;
}

void AppleUSBEHCI::enumerateHub(USBDeviceAddress hubAddr)
{
    UInt8 hubDesc[8];
    IOUSBDevRequest req;

    bzero(hubDesc, sizeof(hubDesc));
    bzero(&req, sizeof(req));
    req.bmRequestType = 0xA0;                 /* device-to-host, class, device */
    req.bRequest = kUSBRqGetDescriptor;
    req.wValue = kUSBHubDescriptorType << 8;
    req.wIndex = 0;
    req.wLength = sizeof(hubDesc);
    req.pData = hubDesc;
    if (controlTransfer(hubAddr, &req) != kIOReturnSuccess || req.wLenDone < 3) {
        EHCI_Error("hub %u GET_DESCRIPTOR(hub) failed", hubAddr);
        return;
    }

    UInt8 nports = hubDesc[2];
    /* bPwrOn2PwrGood is in 2ms units. */
    UInt32 powerGoodMs = (UInt32)hubDesc[5] * 2;
    if (nports == 0 || nports > 15) {
        EHCI_Log("hub %u implausible port count %u", hubAddr, nports);
        return;
    }
    EHCI_Log("hub %u has %u ports, pwr2good %u ms", hubAddr, nports, powerGoodMs);

    for (UInt8 p = 1; p <= nports; p++) {
        if (hubPortRequest(hubAddr, kUSBRqSetFeature, kUSBHubPortFeaturePower, p) != kIOReturnSuccess)
            EHCI_Log("hub %u port %u PORT_POWER failed", hubAddr, p);
    }
    IOSleep(powerGoodMs + 100);

    UInt8 h = hubAddr & 0x7fU;
    _hubPowerGoodMs[h] = (UInt8)(powerGoodMs > 255 ? 255 : powerGoodMs);
    for (UInt8 p = 1; p <= nports; p++) {
        _hubPortRetries[h][p] = kEHCIHubPortRetries;
        enumerateHubPort(hubAddr, p);
    }

    /* From here on the enum thread polls the ports for connect and enable changes. */
    _hubPortCount[h] = nports;
}

// Resets the device on one hub port and publishes it. Returns false when a connected device could
// not be brought up, so the caller can count retries
bool AppleUSBEHCI::enumerateHubPort(USBDeviceAddress hubAddr, UInt8 p)
{
    UInt16 portStatus = 0;
    if (!hubPortStatus(hubAddr, p, &portStatus, NULL))
        return false;
    if (!(portStatus & kUSBHubPortStatusConnection))
        return true;

    (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCConnection, p);

    if (hubPortRequest(hubAddr, kUSBRqSetFeature, kUSBHubPortFeatureReset, p) != kIOReturnSuccess) {
        EHCI_Log("hub %u port %u PORT_RESET failed", hubAddr, p);
        return false;
    }
    IOSleep(60);

    (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCReset, p);
    IOSleep(20);

    if (!hubPortStatus(hubAddr, p, &portStatus, NULL))
        return false;

    if (!(portStatus & kUSBHubPortStatusEnable)) {
        EHCI_Error("hub %u port %u not enabled after reset status=%04x",
                 hubAddr, p, portStatus);
        return false;
    }
    // a full- or low-speed device talks through the nearest high-speed hub's transaction translator
    UInt8 h = hubAddr & 0x7fU;
    if (portStatus & kUSBHubPortStatusHighSpeed) {
        _addrSpeed[0] = kUSBDeviceSpeedHigh;
        _addrTTHub[0] = 0;
        _addrTTPort[0] = 0;
    } else {
        _addrSpeed[0] = (portStatus & kUSBHubPortStatusLowSpeed) ? kUSBDeviceSpeedLow : kUSBDeviceSpeedFull;
        bool hubIsHigh = _addrSpeed[h] == kUSBDeviceSpeedHigh;
        _addrTTHub[0] = hubIsHigh ? h : _addrTTHub[h];
        _addrTTPort[0] = hubIsHigh ? (UInt8)p : _addrTTPort[h];
        EHCI_Log("hub %u port %u %s-speed, split through hub %u port %u", hubAddr, p,
                 _addrSpeed[0] == kUSBDeviceSpeedLow ? "low" : "full", _addrTTHub[0], _addrTTPort[0]);
    }

    UInt8 devClass = 0;
    IOUSBDevice *dev = addressAndPublishDevice("hub port", p, h, &devClass);
    if (!dev)
        return false;

    /* Hubs behind hubs are legal; recursion depth is bounded by the USB
     * spec's 5-tier limit and in practice by the address space. */
    if (devClass == kUSBHubClassCode)
        enumerateHub(dev->GetAddress());
    return true;
}

UInt8 AppleUSBEHCI::childOnHubPort(UInt8 hubAddr, UInt8 port)
{
    for (UInt32 a = 1; a < 128; a++) {
        if (_addrState[a] != kEHCIAddrFree && _addrParent[a] == hubAddr && _addrParentPort[a] == port)
            return (UInt8)a;
    }
    return 0;
}

// One pass over a hub's ports (USB 2.0 11.24.2.7). Every change bit seen is acknowledged. A connect
// change, a port the hub disabled (a device that reset itself or babbled, 11.8.1) or a lost
// connection takes the old device down, and a connected port without a device is enumerated
void AppleUSBEHCI::pollHubPorts(USBDeviceAddress hubAddr)
{
    UInt8 h = hubAddr & 0x7fU;
    UInt8 nports = _hubPortCount[h];
    for (UInt8 p = 1; p <= nports; p++) {
        if (_addrState[h] != kEHCIAddrLive)
            return;

        UInt16 status = 0, change = 0;
        if (!hubPortStatus(hubAddr, p, &status, &change))
            continue;

        if (change & kUSBHubPortChangeConnection)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCConnection, p);
        if (change & kUSBHubPortChangeEnable)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCEnable, p);
        if (change & kUSBHubPortChangeSuspend)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCSuspend, p);
        if (change & kUSBHubPortChangeOverCurrent)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCOverCurrent, p);
        if (change & kUSBHubPortChangeReset)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCReset, p);

        bool connected = (status & kUSBHubPortStatusConnection) != 0;
        UInt8 child = childOnHubPort(h, p);

        if (change)
            EHCI_Log("hub %u port %u status=%04x change=%04x device %u", hubAddr, p, status, change, child);

        if (child && ((change & kUSBHubPortChangeConnection) || !connected ||
                      !(status & kUSBHubPortStatusEnable))) {
            EHCI_Log("hub %u port %u device %u gone (%s)", hubAddr, p, child,
                     !connected ? "disconnect" :
                     (change & kUSBHubPortChangeConnection) ? "reconnect" : "port disabled");
            removeDevice(child);
            child = 0;
        }

        // Over-current switches the port off. Once the condition has cleared the port has to be
        // powered again by the host (11.11, 11.12.5), and a device behind it comes back as a connect
        if ((change & kUSBHubPortChangeOverCurrent) && !(status & kUSBHubPortStatusOverCurrent) &&
            !(status & kUSBHubPortStatusPower)) {
            EHCI_Log("hub %u port %u over-current cleared, powering the port again", hubAddr, p);
            (void)hubPortRequest(hubAddr, kUSBRqSetFeature, kUSBHubPortFeaturePower, p);
            IOSleep((UInt32)_hubPowerGoodMs[h] + 100);
            continue;
        }

        if (change & kUSBHubPortChangeConnection)
            _hubPortRetries[h][p] = kEHCIHubPortRetries;

        if (connected && !child && _hubPortRetries[h][p]) {
            // the connect debounce interval, USB 2.0 7.1.7.3
            if (change & kUSBHubPortChangeConnection)
                IOSleep(100);
            if (enumerateHubPort(hubAddr, p)) {
                _hubPortRetries[h][p] = kEHCIHubPortRetries;
            } else if (--_hubPortRetries[h][p] == 0) {
                EHCI_Error("hub %u port %u giving up until the device is plugged in again", hubAddr, p);
            }
        }
    }
}

// Round-robin over free addresses, so a just-freed address is the last to be handed out again
// and stale I/O from a driver still tearing down cannot reach a new device
UInt8 AppleUSBEHCI::allocAddress(void)
{
    for (UInt32 i = 0; i < 127; i++) {
        UInt8 a = _nextAddress++;
        if (_nextAddress > 127)
            _nextAddress = 1;
        if (_addrState[a] != kEHCIAddrFree)
            continue;
        _addrState[a] = kEHCIAddrReserved;
        _addrDevice[a] = NULL;
        _addrParent[a] = 0;
        _addrParentPort[a] = 0;
        _hubPortCount[a] = 0;
        bzero(_intrDataToggle[a], sizeof(_intrDataToggle[a]));
        bzero(_bulkDataToggle[a], sizeof(_bulkDataToggle[a]));
        return a;
    }
    return 0;
}

// Takes a device and everything behind it off the bus. The address is marked free before the
// device is terminated so a driver still polling it gets kIOReturnNoDevice instead of retrying
void AppleUSBEHCI::removeDevice(UInt8 address)
{
    UInt8 a = address & 0x7fU;
    if (!a || _addrState[a] == kEHCIAddrFree)
        return;

    _hubPortCount[a] = 0;
    for (UInt32 c = 1; c < 128; c++) {
        if (c != a && _addrState[c] != kEHCIAddrFree && _addrParent[c] == a)
            removeDevice((UInt8)c);
    }

    IOUSBDevice *dev = _addrDevice[a];
    _addrDevice[a] = NULL;
    // under the transfer lock, so once this returns no transfer to the address is in flight or starts
    {
        EHCITransferGuard guard(_transferLock);
        _addrState[a] = kEHCIAddrFree;
    }
    _addrParent[a] = 0;
    _addrParentPort[a] = 0;
    EHCI_Error("device %u removed", a);
    if (dev) {
        dev->terminate();
        dev->release();
    }
}

IOUSBDevice *AppleUSBEHCI::addressAndPublishDevice(const char *where, UInt32 port,
                                                   UInt8 parentHub, UInt8 *outDeviceClass)
{
    _addrMaxPacket[0] = _addrSpeed[0] == kUSBDeviceSpeedLow ? 8 : 64;
    IOUSBDeviceDescriptor devdesc;
    bzero(&devdesc, sizeof(devdesc));
    IOUSBDevRequest req;
    bzero(&req, sizeof(req));
    req.bmRequestType = 0x80;
    req.bRequest = kUSBRqGetDescriptor;
    req.wValue = kUSBDeviceDesc << 8;
    req.wIndex = 0;
    req.wLength = 8;
    req.pData = &devdesc;
    if (controlTransfer(0, &req) != kIOReturnSuccess || req.wLenDone < 8) {
        EHCI_Error("%s %u GET_DESCRIPTOR(8) failed", where, port);
        return NULL;
    }

    UInt8 maxPkt0 = devdesc.bMaxPacketSize0 ? devdesc.bMaxPacketSize0 : 64;
    UInt8 newAddr = allocAddress();
    if (!newAddr) {
        EHCI_Log("%s %u no free address", where, port);
        return NULL;
    }
    _addrParent[newAddr] = parentHub;
    _addrParentPort[newAddr] = parentHub ? (UInt8)port : 0;

    bzero(&req, sizeof(req));
    req.bmRequestType = 0x00;
    req.bRequest = kUSBRqSetAddress;
    req.wValue = newAddr;
    if (controlTransfer(0, &req) != kIOReturnSuccess) {
        EHCI_Error("%s %u SET_ADDRESS(%u) failed", where, port, newAddr);
        _addrState[newAddr] = kEHCIAddrFree;
        return NULL;
    }
    IOSleep(2);

    _addrMaxPacket[newAddr] = maxPkt0;
    _addrSpeed[newAddr] = _addrSpeed[0];
    _addrTTHub[newAddr] = _addrTTHub[0];
    _addrTTPort[newAddr] = _addrTTPort[0];
    IOUSBDevice *dev = CreateAndConfigureDevice(newAddr, _addrSpeed[0], maxPkt0);
    if (!dev) {
        EHCI_Log("%s %u CreateAndConfigureDevice failed", where, port);
        _addrState[newAddr] = kEHCIAddrFree;
        return NULL;
    }
    if (!dev->attach(this)) {
        dev->release();
        _addrState[newAddr] = kEHCIAddrFree;
        return NULL;
    }
    if (!dev->start(this)) {
        dev->detach(this);
        dev->release();
        _addrState[newAddr] = kEHCIAddrFree;
        return NULL;
    }
    _addrDevice[newAddr] = dev;
    _hubMultiTT[newAddr] = devdesc.bDeviceClass == kUSBHubClassCode && devdesc.bDeviceProtocol == 2;
    _addrState[newAddr] = kEHCIAddrLive;
    dev->registerService();

    if (dev->SetConfiguration(dev, 1) != kIOReturnSuccess)
        EHCI_Log("%s %u SetConfiguration failed (continuing)", where, port);

    if (outDeviceClass)
        *outDeviceClass = devdesc.bDeviceClass;

    EHCI_Error("%s %u device %u published vid=%04x pid=%04x class=%02x",
             where, port, newAddr, dev->GetVendorID(), dev->GetProductID(),
             devdesc.bDeviceClass);
    return dev;
}

void AppleUSBEHCI::releaseAsyncSchedule(void)
{
    OSSafeReleaseNULL(_qTDMap);
    OSSafeReleaseNULL(_asyncQHMap);
    if (_qTDMem) {
        _qTDMem->complete();
        _qTDMem->release();
        _qTDMem = NULL;
    }
    if (_asyncQHMem) {
        _asyncQHMem->complete();
        _asyncQHMem->release();
        _asyncQHMem = NULL;
    }
    _asyncQH = NULL;
    _qTDPool = NULL;
    _asyncQHPhys = 0;
    _qTDPoolPhys = 0;
}

void AppleUSBEHCI::releasePeriodicSchedule(void)
{
    OSSafeReleaseNULL(_intrTDMap);
    OSSafeReleaseNULL(_intrQHMap);
    OSSafeReleaseNULL(_periodicListMap);
    if (_intrTDMem) {
        _intrTDMem->complete();
        _intrTDMem->release();
        _intrTDMem = NULL;
    }
    if (_intrQHMem) {
        _intrQHMem->complete();
        _intrQHMem->release();
        _intrQHMem = NULL;
    }
    if (_periodicListMem) {
        _periodicListMem->complete();
        _periodicListMem->release();
        _periodicListMem = NULL;
    }
    _periodicList = NULL;
    _periodicListPhys = 0;
    for (UInt32 i = 0; i < kEHCIInSlots; i++) {
        if (_inSlots[i].mem)
            _inSlots[i].mem->complete();
        OSSafeReleaseNULL(_inSlots[i].mem);
        _inSlots[i].qh = NULL;
        _inSlots[i].td = NULL;
    }
}

void AppleUSBEHCI::releaseHardwareResources(void)
{
    if (_opRegs)
        haltController();
    releasePeriodicSchedule();
    releaseAsyncSchedule();
    if (_deviceBase) {
        _deviceBase->release();
        _deviceBase = NULL;
    }
    if (_barDesc) {
        _barDesc->release();
        _barDesc = NULL;
    }
    if (_device) {
        _device->release();
        _device = NULL;
    }
    _capRegs = NULL;
    _opRegs = NULL;
}

/*
 * Opening a pipe is bookkeeping-free here: the queue heads are reprogrammed per
 * transfer from the Endpoint the transfer call passes in. Accept everything the
 * UIM can actually carry and let an unsupported direction fail at transfer
 * time, which is where the caller can report it usefully.
 */
IOReturn AppleUSBEHCI::UIMOpenPipe(USBDeviceAddress address, UInt8 speed, Endpoint *endpoint)
{
    if (!endpoint)
        return kIOReturnSuccess;

    switch (endpoint->transferType) {
    case kUSBControl:
    case kUSBBulk:
    case kUSBInterrupt:
        return kIOReturnSuccess;
    default:
        break;
    }

    EHCI_Log("UIMOpenPipe refusing addr=%u speed=%u ep=%u type=%u dir=%u mps=%u",
             address, speed, endpoint->number, endpoint->transferType,
             endpoint->direction, endpoint->maxPacketSize);
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMClosePipe(USBDeviceAddress, Endpoint *)
{
    return kIOReturnSuccess;
}

// the reads end from the thread that waits for them. Other transfers are over within their time limit
IOReturn AppleUSBEHCI::UIMAbortPipe(USBDeviceAddress address, Endpoint *endpoint)
{
    if (!endpoint)
        return kIOReturnBadArgument;
    if (endpoint->direction != kUSBIn)
        return kIOReturnSuccess;
    EHCITransferGuard guard(_inLock);
    for (UInt32 i = 0; i < kEHCIInSlots; i++) {
        EHCIInSlot *slot = &_inSlots[i];
        if (slot->state != kEHCIInSlotFree && slot->address == (address & 0x7fU) &&
            slot->endpoint == (endpoint->number & 0x0fU) && slot->bulk == (endpoint->transferType == kUSBBulk))
            slot->aborted = true;
    }
    return kIOReturnSuccess;
}

/*
 * CLEAR_FEATURE(ENDPOINT_HALT) resets the device's toggle to DATA0, so the host
 * side has to follow or every transfer after a stall is answered with the wrong
 * PID. Bulk-only mass storage leans on this for its error recovery.
 */
IOReturn AppleUSBEHCI::UIMClearPipeStall(USBDeviceAddress address, Endpoint *endpoint)
{
    if (!endpoint)
        return kIOReturnBadArgument;
    if (endpoint->transferType == kUSBInterrupt)
        _intrDataToggle[address & 0x7fU][endpoint->number & 0x0fU] = 0;
    if (endpoint->transferType != kUSBBulk)
        return kIOReturnSuccess;

    bool isOut = (endpoint->direction == kUSBOut);
    UInt8 epNum = endpoint->number & 0x0fU;

    _bulkDataToggle[address & 0x7fU][epNum][isOut ? 1 : 0] = 0;

    IOUSBDevRequest req;
    bzero(&req, sizeof(req));
    req.bmRequestType = 0x02;               /* host-to-device, standard, endpoint */
    req.bRequest = kUSBRqClearFeature;
    req.wValue = 0;                         /* ENDPOINT_HALT */
    req.wIndex = (UInt16)(epNum | (isOut ? 0x00 : 0x80));
    req.wLength = 0;

    IOReturn ret = controlTransfer(address, &req);
    EHCI_Log("clear stall addr=%u ep=%u %s ret=%08x",
             address, epNum, isOut ? "OUT" : "IN", ret);
    return ret;
}

IOReturn AppleUSBEHCI::UIMDeviceRequest(IOUSBDevRequest *request, USBDeviceAddress address)
{
    return controlTransfer(address, request);
}

IOReturn AppleUSBEHCI::UIMReadWrite(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                                    Endpoint *endpoint, bool isWrite)
{
    if (!endpoint)
        return kIOReturnBadArgument;
    if (endpoint->transferType == kUSBBulk)
        return bulkTransfer(buffer, address, endpoint, isWrite);
    if (isWrite)
        return kIOReturnUnsupported;
    UInt32 moved = 0;
    return readIn(buffer, address, endpoint, buffer ? (UInt32)buffer->getLength() : 0, &moved);
}

IOReturn AppleUSBEHCI::UIMInitialize(IOService *)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMFinalize()
{
    _enumRunning = false;
    enablePeriodicSchedule(false);
    enableAsyncSchedule(false);
    runController(false);
    _uimInitialized = false;
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::UIMCreateControlEndpoint(UInt8, UInt8, UInt16, UInt8,
                                                USBDeviceAddress, int)
{
    return kIOReturnUnsupported;
}

/*
 * Endpoints are not tracked: the single async queue head is reprogrammed per
 * transfer from the Endpoint passed to UIMReadWrite. All that is needed here is
 * to start the endpoint on DATA0, as the USB spec requires after configuration.
 */
IOReturn AppleUSBEHCI::UIMCreateBulkEndpoint(UInt8 functionAddress, UInt8 endpointNumber,
                                             UInt8 direction, UInt8, UInt16,
                                             USBDeviceAddress, int)
{
    if ((direction != kUSBOut) && (direction != kUSBIn))
        return kIOReturnBadArgument;
    _bulkDataToggle[functionAddress & 0x7fU][endpointNumber & 0x0fU]
                   [(direction == kUSBOut) ? 1 : 0] = 0;
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::UIMCreateInterruptEndpoint(short, short, UInt8, short,
                                                  UInt16, short,
                                                  USBDeviceAddress, int)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMCreateIsochEndpoint(short, short, UInt32, UInt8,
                                              USBDeviceAddress, int)
{
    return kIOReturnUnsupported;
}

UInt32 AppleUSBEHCI::GetBandwidthAvailable()
{
    return _bandwidthAvailable;
}

UInt64 AppleUSBEHCI::GetFrameNumber()
{
    return _frameNumber;
}

UInt32 AppleUSBEHCI::GetFrameNumber32()
{
    return (UInt32)_frameNumber;
}

IOReturn AppleUSBEHCI::GetFrameNumberWithTime(UInt64 *frameNumber,
                                              AbsoluteTime *theTime)
{
    if (frameNumber)
        *frameNumber = GetFrameNumber();
    if (theTime)
        clock_get_uptime(theTime);
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::GatedGetFrameNumberWithTime(OSObject *owner,
                                                   void *arg0, void *arg1,
                                                   void *, void *)
{
    AppleUSBEHCI *me = OSDynamicCast(AppleUSBEHCI, owner);
    if (!me)
        return kIOReturnBadArgument;
    return me->GetFrameNumberWithTime((UInt64 *)arg0, (AbsoluteTime *)arg1);
}

IODMACommand *AppleUSBEHCI::GetNewDMACommand()
{
    return IODMACommand::withSpecification(kIODMACommandOutputHost32, 32, PAGE_SIZE,
        (IODMACommand::MappingOptions)(IODMACommand::kMapped | IODMACommand::kIterateOnly));
}

IOReturn AppleUSBEHCI::ResetControllerState()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::RestartControllerFromReset()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::SaveControllerStateForSleep()
{
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::RestoreControllerStateFromSleep()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::DozeController()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::WakeControllerFromDoze()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMEnableAddressEndpoints(USBDeviceAddress, bool)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMEnableAllEndpoints(bool)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::EnableInterruptsFromController(bool)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::DeallocateITD(EHCIIsochTransferDescriptorPtr)
{
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::DeallocateSITD(EHCISplitIsochTransferDescriptorPtr)
{
    return kIOReturnSuccess;
}
