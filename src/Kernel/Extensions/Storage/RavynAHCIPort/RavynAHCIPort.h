/*
 * RavynAHCIPort: minimal driver for AHCI SATA controllers
 *
 * Copyright (C) 2026 Zoe Knox. All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#ifndef _RAVYN_AHCI_PORT_H
#define _RAVYN_AHCI_PORT_H

#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/storage/IOBlockStorageDevice.h>
#include "AHCI.h"

#define kAssignedAddrKey "assigned-addresses"
extern void AHCI_Log(const char *fmt, ...);

class RavynAHCIDisk;

class RavynAHCIPort : public IOService
{
    OSDeclareDefaultStructors(RavynAHCIPort);
    friend class RavynAHCIDisk;

public:
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;

    /* Public block I/O interface (called by RavynAHCIDisk) */
    IOReturn doRead (uint32_t portIndex, uint64_t lba, uint32_t sectors,
                     IOMemoryDescriptor *buffer, uint64_t bufOff);
    IOReturn doWrite(uint32_t portIndex, uint64_t lba, uint32_t sectors,
                     IOMemoryDescriptor *buffer, uint64_t bufOff);
    IOReturn doFlush(uint32_t portIndex);
    IOReturn doTrim (uint32_t portIndex, IOBlockStorageDeviceExtent *extents, uint32_t count);

    /* what the disk nub shows in the registry */
    uint32_t     queueDepth  (uint32_t portIndex) const;   /* 0 = one command at a time */
    const char * queueStatus (uint32_t portIndex) const;
    bool         trimEnabled (uint32_t portIndex) const;
    const char * trimSupport (uint32_t portIndex) const;
    const char * trimStatus  (uint32_t portIndex) const;
    uint32_t     rotationRate(uint32_t portIndex) const;

    uint64_t sectorCount(uint32_t portIndex) const;

    const char *modelString   (uint32_t portIndex) const;
    const char *serialString  (uint32_t portIndex) const;
    const char *firmwareString(uint32_t portIndex) const;

private:
    struct PortState {
        bool                       valid;
        uint32_t                   port;
        IOBufferMemoryDescriptor * mem;
        volatile uint8_t         * memVirt;
        IOPhysicalAddress          memPhys;
        uint64_t                   sectorCount;
        bool                       lba48;
        bool                       probing;    /* start() is still looking at the disk: short waits, one try */
        char                       model[41];
        char                       serial[21];
        char                       firmware[9];

        /* NCQ. The masks have a bit per slot and are only touched under fCommandLock. */
        bool                       ncq;        /* queued reads and writes are in use */
        const char               * ncqStatus;
        bool                       ncqDropped; /* just fell back to single commands, the nub is not told yet */
        IOBufferMemoryDescriptor * ncqMem;     /* one command table per slot */
        volatile uint8_t         * ncqVirt;
        IOPhysicalAddress          ncqPhys;
        uint32_t                   ncqDepth;
        uint32_t                   ncqMask;
        uint32_t                   ncqBusy;    /* slots that belong to a request */
        uint32_t                   ncqIssued;  /* of these, the ones the disk works on */
        uint32_t                   ncqDone;
        uint32_t                   ncqFailed;
        uint32_t                   ncqErrors;
        bool                       ncqRecovering;
        bool                       exclusive;  /* a command that must not mix with queued ones waits or runs */

        /* TRIM */
        bool                       trimCapable;
        bool                       trimOn;
        const char               * trimSupport;
        const char               * trimStatus;
        uint32_t                   rotation;
    };

    /* a piece of a request while it is in the queue */
    struct QueuedChunk {
        int                        slot;
        uint64_t                   lba;
        uint64_t                   offset;
        uint32_t                   bytes;
    };

    IOPCIDevice         * fProvider;
    IOMemoryDescriptor  * fABARDesc;
    IOMemoryMap         * fABARMap;
    volatile uint8_t    * fABAR;
    IOLock              * fCommandLock;  /* serializes slot-0 commands */
    IOWorkLoop          * fWorkLoop;
    IOInterruptEventSource * fInterruptSource;
    bool                  fInterruptsEnabled;  /* false => issueCommand falls back to pure polling */
    uint32_t              fWaitChannel;        /* IOLockSleep/Wakeup event address, no real content */
    uint32_t              fPortErrors[32];     /* fatal PxIS bits the ISR acked, under fCommandLock */
    bool                  fS64A;               /* CAP.S64A: PRDs may point above 4 GiB */
    bool                  fCommandBusy;        /* a command owns slot 0 + dmaBuf, even while its issuer sleeps */
    /* One nub per populated SATA port (indexed like fPorts) -- the storage
     * stack (GPT scheme + AppleFileSystemDriver's boot-uuid match) picks the
     * right one; we don't special-case a single "the disk" here. */
    RavynAHCIDisk       * fDiskNubs[32];
    PortState             fPorts[32];

    inline uint32_t hbaRead32(uint32_t offset) const
        { return *(volatile uint32_t *)(fABAR + offset); }
    inline void hbaWrite32(uint32_t offset, uint32_t val) const
        { *(volatile uint32_t *)(fABAR + offset) = val; }
    inline uint32_t portRead32(int port, uint32_t reg) const
        { return hbaRead32(PORT_REGS_BASE + port * PORT_REGS_SIZE + reg); }
    inline void portWrite32(int port, uint32_t reg, uint32_t val) const
        { hbaWrite32(PORT_REGS_BASE + port * PORT_REGS_SIZE + reg, val); }

    bool allocPortMemory(PortState &portState);
    void freePortMemory(PortState &portState);
    bool stopPortEngine(uint32_t port);
    bool startPortEngine(uint32_t port);
    bool resetPort(uint32_t port);
    bool recoverWedgedPort(const PortState &portState);
    bool rebasePort(PortState &portState);
    bool waitWhileBusy(uint32_t port, uint32_t timeoutMs);

    /* With sg/nsg the HBA moves the data straight to or from those physical
     * ranges and buffer must be NULL, otherwise it goes through the port's
     * 16 KiB bounce area. */
    bool issueCommand(PortState  &portState,
                      uint8_t     ataCommand,
                      uint64_t    lba,
                      uint16_t    sectorCount,
                      void      * buffer,
                      uint32_t    byteCount,
                      bool        write,
                      const AHCIPhysRegionDesc *sg = NULL,
                      uint32_t    nsg = 0,
                      uint8_t     features = 0);
    bool runCommand(PortState  &portState,
                      uint8_t     ataCommand,
                      uint64_t    lba,
                      uint16_t    sectorCount,
                      void      * buffer,
                      uint32_t    byteCount,
                      bool        write,
                      const AHCIPhysRegionDesc *sg,
                      uint32_t    nsg,
                      uint8_t     features,
                      bool * again);
    void pauseLocked(void);
    bool waitReadyLocked(uint32_t port, uint32_t timeoutMs);

    uint32_t buildSG(IOMemoryDescriptor *buffer, uint64_t offset, uint32_t bytes,
                     AHCIPhysRegionDesc *sg, uint32_t *nsg) const;
    IOReturn doTransfer(uint32_t portIndex, uint64_t lba, uint32_t sectors,
                        IOMemoryDescriptor *buffer, uint64_t bufOff, bool write);

    IOReturn doTransferSingle(PortState &portState, uint64_t lba, uint32_t sectors,
                        IOMemoryDescriptor *buffer, uint64_t bufOff, bool write);

    /* NCQ, the Locked ones with fCommandLock held */
    void setupQueue(PortState &portState, const uint16_t *id);
    void setupTrim(PortState &portState, const uint16_t *id);
    int  takeSlotLocked(PortState &portState, bool wait);
    void dropSlotLocked(PortState &portState, int slot);
    bool issueQueuedLocked(PortState &portState, int slot, uint64_t lba, uint32_t sectors, bool write,
                           const AHCIPhysRegionDesc *sg, uint32_t nsg);
    void reapQueueLocked(PortState &portState);
    void failQueueLocked(PortState &portState);
    bool waitQueuedLocked(PortState &portState, int slot);

    bool identifyDevice(PortState &portState, uint16_t *identifyWords512);

    /* Chunked DMA helpers (bounce-buffer based) */
    bool readDMAExt (PortState  &portState,
                     uint64_t    lba,
                     uint32_t    sectorCount,
                     void      * buffer,
                     uint32_t    bufferBytes);

    bool writeDMAExt(PortState  &portState,
                     uint64_t    lba,
                     uint32_t    sectorCount,
                     void      * buffer,
                     uint32_t    bufferBytes);

    bool flushCache  (PortState &portState);

    /*
     * Read the primary GPT for this port and return a retained content hint
     * string for the requested GPT entry index starting at 0.
     * Returns NULL if GPT is absent/invalid, the entry is unused, or on I/O
     * failure. The hint is used by AppleFileSystemDriver to match media.
     */
    OSString *copyGPTPartitionContentHint(PortState &portState,
                                          uint32_t   partitionIndex);

    void interruptOccurred(IOInterruptEventSource *sender, int count);
    static void interruptOccurredStatic(OSObject *owner, IOInterruptEventSource *sender, int count);

    void parseIdentifyData(PortState &portState, const uint16_t *id);
    static void ataSwapString(char           * dst,
                              size_t           dstLen,
                              const uint16_t * srcWords,
                              size_t           wordCount);
};

#endif /* _RAVYN_AHCI_PORT_H */

