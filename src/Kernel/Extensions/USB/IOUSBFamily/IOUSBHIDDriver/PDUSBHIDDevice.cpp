// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
#include "PDUSBHIDDevice.h"
#include "PDHIDEventQueue.h"

#include <IOKit/IOLib.h>
#include <IOKit/usb/IOUSBDevice.h>
#include <kern/thread.h>

#define super IOHIDDevice
OSDefineMetaClassAndStructors(PDUSBHIDDevice, IOHIDDevice);

// PureDarwin's IOUSBFamily leaves GetDevice/GetInterfaceNumber/GetLocationID unimplemented
// (the kernel collection binds them to panic): read what the nubs publish instead
static UInt32
pdNumberProperty(const IORegistryEntry *entry, const char *key)
{
	OSNumber *n = entry ? OSDynamicCast(OSNumber, entry->getProperty(key)) : NULL;

	return n ? n->unsigned32BitValue() : 0;
}

enum {
	kHIDDescriptorReport = 0x22,
	kHIDRequestGetReport = 0x01,
	kHIDRequestSetReport = 0x09,
	kHIDRequestSetIdle = 0x0a,
	kHIDRequestSetProtocol = 0x0b,
	kHIDMaxReportDescriptor = 4096,
	kHIDMaxReport = 4096,
};

// what a boot keyboard and a boot mouse send in boot protocol (HID 1.11 appendix E.6 and E.10)
static const UInt8 kBootKeyboard[] = {
	0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01,
	0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x05, 0x75, 0x01,
	0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x01, 0x95, 0x06,
	0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xc0,
};
static const UInt8 kBootMouse[] = {
	0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x09, 0x01, 0xa1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x03,
	0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
	0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06,
	0xc0, 0xc0,
};

// HID 1.11: a six-byte header followed by bNumDescriptors three-byte entries.
static inline uint16_t
pdUSBHIDReportDescriptorLength(const uint8_t *bytes, size_t length)
{
    if (!bytes || length < 6 || bytes[1] != 0x21 || bytes[0] < 6 || bytes[0] > length)
        return 0;
    size_t end = bytes[0];
    if ((size_t)bytes[5] > (end - 6) / 3)
        return 0;
    for (size_t i = 0; i < bytes[5]; ++i) {
        size_t off = 6 + 3 * i;
        if (bytes[off] == 0x22)
            return (uint16_t)(bytes[off + 1] | ((uint16_t)bytes[off + 2] << 8));
    }
    return 0;
}

// walks the short items of a report descriptor (HID 1.11 section 6.2.2.2) for a Report ID or the LED page
static bool
pdReportDescriptorHasIDsOrLEDs(const UInt8 *d, size_t len)
{
	size_t i = 0;

	while (i < len) {
		UInt8 prefix = d[i];
		size_t size = (prefix & 3) == 3 ? 4 : (prefix & 3);

		if (prefix == 0xfe) {
			if (i + 1 >= len) break;
			i += 3 + d[i + 1];
			continue;
		}
		if ((prefix & 0xfc) == 0x84) return true;
		if ((prefix & 0xfc) == 0x04 && size && i + 1 < len && d[i + 1] == 0x08 &&
		    (size == 1 || (i + 2 < len && d[i + 2] == 0)))
			return true;
		i += 1 + size;
	}
	return false;
}

IOReturn
PDUSBHIDDevice::classRequest(bool in, UInt8 request, UInt16 value, void *data, UInt16 length, UInt32 *done)
{
	IOUSBDevRequest req;
	IOReturn kr;

	bzero(&req, sizeof(req));
	req.bmRequestType = in ? 0xa1 : 0x21;	// class, interface
	req.bRequest = request;
	req.wValue = value;
	req.wIndex = (UInt16)pdNumberProperty(fInterface, "bInterfaceNumber");
	req.wLength = length;
	req.pData = data;
	kr = fInterface->DeviceRequest(&req);
	if (done != NULL) {
		*done = req.wLenDone;
	}
	return kr;
}

// the report descriptor of the interface, NULL when the device doesn't give one
OSData *
PDUSBHIDDevice::readDescriptor(void)
{
	const UInt16 ifnum = (UInt16)pdNumberProperty(fInterface, "bInterfaceNumber");
	UInt16 length = kHIDMaxReportDescriptor;
	OSData *data = NULL;
	IOUSBDevRequest req;
	uint8_t hid[255];
	void *buf;

	// its length is in the HID descriptor. A device that refuses this request may still give the report
	// descriptor, whose end the short transfer shows
	bzero(hid, sizeof(hid));
	bzero(&req, sizeof(req));
	req.bmRequestType = 0x81;
	req.bRequest = 6;
	req.wValue = 0x21 << 8;
	req.wIndex = ifnum;
	req.wLength = 9;
	req.pData = hid;
	if (fInterface->DeviceRequest(&req) == kIOReturnSuccess && req.wLenDone >= 9) {
		if (hid[0] > req.wLenDone) {
			req.wLength = hid[0];
			req.wLenDone = 0;
			if (fInterface->DeviceRequest(&req) != kIOReturnSuccess)
				req.wLenDone = 0;
		}
		UInt16 said = pdUSBHIDReportDescriptorLength(hid, req.wLenDone);
		if (said != 0 && said <= kHIDMaxReportDescriptor)
			length = said;
	}

	buf = IOMalloc(length);
	if (buf == NULL)
		return NULL;
	// mice that have just been reset can miss the first request
	for (int i = 0; i < 3 && data == NULL; i++) {
		if (i > 0)
			IOSleep(50);
		bzero(buf, length);
		bzero(&req, sizeof(req));
		req.bmRequestType = 0x81;
		req.bRequest = 6;
		req.wValue = kHIDDescriptorReport << 8;
		req.wIndex = ifnum;
		req.wLength = length;
		req.pData = buf;
		if (fInterface->DeviceRequest(&req) == kIOReturnSuccess && req.wLenDone != 0 && req.wLenDone <= length)
			data = OSData::withBytes(buf, req.wLenDone);
	}
	IOFree(buf, length);
	return data;
}

// for a boot keyboard or mouse whose own descriptor can't be read: boot protocol, whose reports are known
OSData *
PDUSBHIDDevice::bootDescriptor(void)
{
	UInt32 protocol = pdNumberProperty(fInterface, "bInterfaceProtocol");

	if (pdNumberProperty(fInterface, "bInterfaceSubClass") != 1 || (protocol != 1 && protocol != 2))
		return NULL;
	IOLog("PDUSBHIDDevice: no report descriptor, using boot protocol\n");
	classRequest(false, kHIDRequestSetProtocol, 0, NULL, 0, NULL);
	return protocol == 1 ? OSData::withBytes(kBootKeyboard, sizeof(kBootKeyboard))
	    : OSData::withBytes(kBootMouse, sizeof(kBootMouse));
}

bool
PDUSBHIDDevice::handleStart(IOService *provider)
{
    IOUSBFindEndpointRequest pipeReq;
    thread_t th;
    IOReturn kr;
    IOUSBInterface *interface = OSDynamicCast(IOUSBInterface, provider);

    if (!super::handleStart(provider)) return false;
    setProperty("HIDDefaultBehavior", kOSBooleanTrue);
    if (!interface || !interface->open(this)) {
        IOLog("PDUSBHIDDevice: cannot open the interface\n");
        return false;
    }
    fInterface = interface;
    fInterface->retain();

    // a boot interface may have been left in boot protocol by firmware. The
    // report descriptor describes report protocol, including report IDs/NKRO.
    // Report protocol is what a device starts in, so one that refuses the request is in it already
    if (pdNumberProperty(fInterface, "bInterfaceSubClass") == 1 &&
        (kr = classRequest(false, kHIDRequestSetProtocol, 1, NULL, 0, NULL)) != kIOReturnSuccess)
        IOLog("PDUSBHIDDevice: SET_PROTOCOL failed 0x%x (continuing)\n", kr);
    fDescriptor = readDescriptor();
    if (!fDescriptor) fDescriptor = bootDescriptor();
    if (!fDescriptor) {
        IOLog("PDUSBHIDDevice: no valid report descriptor\n");
        goto fail;
    }

    bzero(&pipeReq, sizeof(pipeReq));
    pipeReq.type = kUSBInterrupt;
    pipeReq.direction = kUSBIn;
    fInPipe = fInterface->FindNextPipe(NULL, &pipeReq, true);
    if (!fInPipe) {
        IOLog("PDUSBHIDDevice: no interrupt-IN pipe\n");
        goto fail;
    }
    fMaxPacket = (fInPipe->GetMaxPacketSize() & 0x7ff) *
        (1 + ((fInPipe->GetMaxPacketSize() >> 11) & 3));
    if (!fMaxPacket || fMaxPacket > 3072) goto fail;
    fReadBuffer = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIODirectionIn, fMaxPacket);
    if (!fReadBuffer) goto fail;

    classRequest(false, kHIDRequestSetIdle, 0, NULL, 0, NULL);

    // IOHIDEventDriver drives the LEDs a descriptor declares. A boot keyboard that declares none
    // still takes the one-byte LED output report of HID 1.11 appendix B.1
    if (pdNumberProperty(fInterface, "bInterfaceSubClass") == 1 &&
        pdNumberProperty(fInterface, "bInterfaceProtocol") == 1 &&
        !pdReportDescriptorHasIDsOrLEDs((const UInt8 *)fDescriptor->getBytesNoCopy(), fDescriptor->getLength()))
        fLEDHandler = PDHIDRegisterLEDHandler(&PDUSBHIDDevice::setLEDs, this);
    fRunning = true;
    fPolling = true;
    retain();
    if (kernel_thread_start(&PDUSBHIDDevice::pollThread, this, &th) != KERN_SUCCESS) {
        fPolling = false;
        release();
        goto fail;
    }
    thread_deallocate(th);
    IOLog("PDUSBHIDDevice: USB %04x:%04x interface %u descriptor %u bytes endpoint %u packet %u\n",
        (unsigned)pdNumberProperty(fInterface->getProvider(), "idVendor"),
        (unsigned)pdNumberProperty(fInterface->getProvider(), "idProduct"),
        (unsigned)pdNumberProperty(fInterface, "bInterfaceNumber"),
        (unsigned)fDescriptor->getLength(), fInPipe->GetEndpointNumber(), fMaxPacket);
    return true;
fail:
    fRunning = false;
    if (fLEDHandler) PDHIDUnregisterLEDHandler(&PDUSBHIDDevice::setLEDs, this);
    fLEDHandler = false;
    fInterface->close(this);
    return false;
}

void
PDUSBHIDDevice::handleStop(IOService *provider)
{
	fRunning = false;
	if (fLEDHandler) {
		PDHIDUnregisterLEDHandler(&PDUSBHIDDevice::setLEDs, this);
		fLEDHandler = false;
	}
	// a read waits for the next report, abort it until the reader has left its loop,
	// then once more for one queued between its check of fRunning and its Read. Reads have no
	// timeout, so give up after 2 s: the reader holds a reference and leaves once its read ends
	for (int i = 0; fPolling; i++) {
		if (i == 200) {
			IOLog("PDUSBHIDDevice: the reader did not stop, going on\n");
			break;
		}
		if (fInPipe != NULL)
			fInPipe->Abort();
		IOSleep(10);
	}
	if (fInPipe != NULL)
		fInPipe->Abort();
	if (fInterface != NULL && fInterface->isOpen(this)) {
		fInterface->close(this);
	}
	super::handleStop(provider);
}

void
PDUSBHIDDevice::free(void)
{
	OSSafeReleaseNULL(fReadBuffer);
	OSSafeReleaseNULL(fInPipe);
	OSSafeReleaseNULL(fDescriptor);
	OSSafeReleaseNULL(fInterface);
	super::free();
}

void
PDUSBHIDDevice::pollThread(void *arg, wait_result_t wr)
{
	PDUSBHIDDevice *self = (PDUSBHIDDevice *)arg;

	(void)wr;
	self->pollLoop();
	self->fPolling = false;
	self->release();
	thread_terminate(current_thread());
}

// known once IOHIDDevice has read the descriptor, 0 before
UInt32
PDUSBHIDDevice::maxInputReport(void)
{
	UInt32 size = pdNumberProperty(this, kIOHIDMaxInputReportSizeKey);

	return size > kHIDMaxReport ? kHIDMaxReport : size;
}

void
PDUSBHIDDevice::pollLoop(void)
{
	const UInt32 room = kHIDMaxReport + fMaxPacket;
	UInt8 *report = (UInt8 *)IOMalloc(room);
	UInt32 have = 0, errors = 0;

	while (fRunning && report != NULL) {
		IOByteCount done = fMaxPacket;
		// waits for the next report, or the abort handleStop() sends
		IOReturn kr = fInPipe->Read(fReadBuffer, 0, 0, fMaxPacket, (IOUSBCompletion *)NULL, &done);

		if (!fRunning)
			break;
		if (kr == kIOReturnSuccess && done <= fMaxPacket) {
			errors = 0;
			bcopy(fReadBuffer->getBytesNoCopy(), report + have, done);
			have += (UInt32)done;
			// a report longer than a packet ends with a short one or at its full size
			if (have == 0 || (done == fMaxPacket && have < maxInputReport()))
				continue;
			IOBufferMemoryDescriptor *md =
			    IOBufferMemoryDescriptor::withBytes(report, have, kIODirectionNone);
			if (md != NULL) {
				handleReport(md, kIOHIDReportTypeInput);
				md->release();
			}
			have = 0;
			continue;
		}
		have = 0;
		if (kr == kIOReturnNotAttached || kr == kIOReturnNoDevice)
			break;
		if (kr == kIOReturnAborted || kr == kIOUSBTransactionTimeout) {
			IOSleep(2);
			continue;
		}
		// the pipe takes no read after an error until it is cleared, whatever the error was
		if (errors == 0)
			IOLog("PDUSBHIDDevice: read of endpoint %u failed 0x%x, clearing it\n",
			    fInPipe->GetEndpointNumber(), kr);
		fInPipe->ClearPipeStall(true);
		IOSleep(errors < 6 ? 10U << errors : 500);
		errors++;
	}
	if (report != NULL)
		IOFree(report, room);
}

// SET_REPORT (HID 1.11 section 7.2.2) of output report 0 carrying the lock LED bits
void
PDUSBHIDDevice::setLEDs(void *target, UInt8 leds)
{
	PDUSBHIDDevice *self = (PDUSBHIDDevice *)target;
	IOReturn kr;

	if (!self->fRunning) return;
	kr = self->classRequest(false, kHIDRequestSetReport, 0x0200, &leds, 1, NULL);
	if (kr != kIOReturnSuccess)
		IOLog("PDUSBHIDDevice: SET_REPORT LEDs 0x%02x failed 0x%x\n", leds, kr);
}

IOReturn
PDUSBHIDDevice::newReportDescriptor(IOMemoryDescriptor **descriptor) const
{
	IOBufferMemoryDescriptor *md;

	if (fDescriptor == NULL) {
		return kIOReturnNotReady;
	}
	md = IOBufferMemoryDescriptor::withBytes(fDescriptor->getBytesNoCopy(), fDescriptor->getLength(),
	    kIODirectionNone);
	if (md == NULL) {
		return kIOReturnNoMemory;
	}
	*descriptor = md;
	return kIOReturnSuccess;
}

OSString *
PDUSBHIDDevice::newTransportString() const
{
	return OSString::withCString("USB");
}

OSNumber *
PDUSBHIDDevice::newVendorIDNumber() const
{
	IORegistryEntry *dev = fInterface ? fInterface->getProvider() : NULL;

	return dev ? OSNumber::withNumber(pdNumberProperty(dev, "idVendor"), 32) : NULL;
}

OSNumber *
PDUSBHIDDevice::newProductIDNumber() const
{
	IORegistryEntry *dev = fInterface ? fInterface->getProvider() : NULL;

	return dev ? OSNumber::withNumber(pdNumberProperty(dev, "idProduct"), 32) : NULL;
}

OSNumber *
PDUSBHIDDevice::newLocationIDNumber() const
{
	IORegistryEntry *dev = fInterface ? fInterface->getProvider() : NULL;

	return dev ? OSNumber::withNumber(pdNumberProperty(dev, "locationID"), 32) : NULL;
}

// Report type: input 1, output 2, feature 3 in the request's high byte, the ID in the low byte
IOReturn
PDUSBHIDDevice::getReport(IOMemoryDescriptor *report, IOHIDReportType reportType, IOOptionBits options)
{
	if (!report || report->getLength() > 0xffff || reportType > kIOHIDReportTypeFeature)
		return kIOReturnBadArgument;
	UInt32 done = 0, len = (UInt32)report->getLength();
	void *buf = IOMalloc(len ? len : 1);
	IOReturn kr;

	if (buf == NULL) {
		return kIOReturnNoMemory;
	}
	kr = classRequest(true, kHIDRequestGetReport, (UInt16)(((reportType + 1) << 8) | (options & 0xff)), buf,
	    (UInt16)len, &done);
	if (kr == kIOReturnSuccess) {
		if (done > len || report->writeBytes(0, buf, done) != done)
			kr = kIOReturnOverrun;
	}
	IOFree(buf, len ? len : 1);
	return kr;
}

IOReturn
PDUSBHIDDevice::setReport(IOMemoryDescriptor *report, IOHIDReportType reportType, IOOptionBits options)
{
	if (!report || report->getLength() > 0xffff || reportType > kIOHIDReportTypeFeature)
		return kIOReturnBadArgument;
	UInt32 len = (UInt32)report->getLength();
	void *buf = IOMalloc(len ? len : 1);
	IOReturn kr;

	if (buf == NULL) {
		return kIOReturnNoMemory;
	}
	report->readBytes(0, buf, len);
	kr = classRequest(false, kHIDRequestSetReport, (UInt16)(((reportType + 1) << 8) | (options & 0xff)), buf,
	    (UInt16)len, NULL);
	IOFree(buf, len ? len : 1);
	return kr;
}

bool
PDUSBHIDDevice::willTerminate(IOService *provider, IOOptionBits options)
{
	fRunning = false;
	if (fInPipe) {
	    fInPipe->Abort();
	}
	return super::willTerminate(provider, options);
}

bool
PDUSBHIDDevice::didTerminate(IOService *provider, IOOptionBits options, bool *defer)
{
	if (fInterface && fInterface->isOpen(this)) {
	    fInterface->close(this);
	}
	return super::didTerminate(provider, options, defer);
}
