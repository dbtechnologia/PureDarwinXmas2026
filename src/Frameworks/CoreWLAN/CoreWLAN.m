// CoreWLAN.m - the Wi-Fi interface for apps, over pdwifi, the code wifiutil and the Wi-Fi menu use
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <string.h>
#include "pdwifi.h"

// no radio, no such interface or the radio off: as an interface that names no device, every property is empty

// CWErr's values for what a scan or a join can end with
enum { kCWInvalidParameterErr = -3900, kCWUnknownErr = -3902, kCWTimeoutErr = -3905 };
// CWSecurity, CWInterfaceMode, CWChannelBand and CWChannelWidth, the values used here
enum { kCWSecurityNone = 0, kCWSecurityWEP = 1, kCWSecurityWPAPersonal = 2, kCWSecurityWPA2Personal = 4 };
enum { kCWInterfaceModeStation = 1 };
enum { kCWChannelBand2GHz = 1, kCWChannelBand5GHz = 2 };
enum { kCWChannelWidth20MHz = 1 };
static const NSInteger kCWSecurityUnknown = NSIntegerMax;

static NSString *PDString(const char *utf8) { return utf8 ? [NSString stringWithUTF8String:utf8] : nil; }

static NSString *PDAddress(const uint8_t a[6])
{
    return [NSString stringWithFormat:@"%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]];
}

static NSInteger PDSecurity(const pdwifi_network *n)
{
    if (!n->secure || n->security == NULL)
        return kCWSecurityNone;
    if (strcmp(n->security, "WEP") == 0)
        return kCWSecurityWEP;
    return strcmp(n->security, "WPA") == 0 ? kCWSecurityWPAPersonal : kCWSecurityWPA2Personal;
}

// apps get these two from an interface, the export list the framework stubs are made from does not name them
#define PD_NOT_EXPORTED __attribute__((visibility("hidden")))

PD_NOT_EXPORTED
@interface CWChannel : NSObject <NSCopying>
@end

@implementation CWChannel {
    NSInteger _number;
}
- (instancetype)initWithNumber:(NSInteger)number
{
    if ((self = [super init]) != nil)
        _number = number;
    return self;
}
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSInteger)channelNumber { return _number; }
- (NSInteger)channelBand { return _number <= 14 ? kCWChannelBand2GHz : kCWChannelBand5GHz; }
// the driver interface does not tell wider ones apart
- (NSInteger)channelWidth { return kCWChannelWidth20MHz; }
- (BOOL)isEqualToChannel:(CWChannel *)other { return [other channelNumber] == _number; }
- (BOOL)isEqual:(id)other { return [other isKindOfClass:[CWChannel class]] && [self isEqualToChannel:other]; }
- (NSUInteger)hash { return (NSUInteger)_number; }
@end

PD_NOT_EXPORTED
@interface CWNetwork : NSObject <NSCopying>
@end

@implementation CWNetwork {
    pdwifi_network _network;
}
- (instancetype)initWithNetwork:(const pdwifi_network *)network
{
    if ((self = [super init]) != nil)
        _network = *network;
    return self;
}
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSString *)ssid { return PDString(_network.ssid); }
- (NSData *)ssidData { return [NSData dataWithBytes:_network.ssid length:strlen(_network.ssid)]; }
- (NSString *)bssid { return PDAddress(_network.bssid); }
- (NSInteger)rssiValue { return _network.rssi; }
- (NSInteger)noiseMeasurement { return 0; }
- (CWChannel *)wlanChannel { return [[[CWChannel alloc] initWithNumber:_network.channel] autorelease]; }
- (NSData *)informationElementData { return nil; }
- (NSString *)countryCode { return nil; }
- (NSInteger)beaconInterval { return 0; }
- (BOOL)ibss { return NO; }
- (BOOL)supportsSecurity:(NSInteger)security { return security == PDSecurity(&_network); }
- (BOOL)supportsPHYMode:(NSInteger)mode { return NO; }
- (BOOL)isEqualToNetwork:(CWNetwork *)other { return [[other ssid] isEqual:[self ssid]] && [[other bssid] isEqual:[self bssid]]; }
- (BOOL)isEqual:(id)other { return [other isKindOfClass:[CWNetwork class]] && [self isEqualToNetwork:other]; }
- (NSUInteger)hash { return [[self ssid] hash]; }
@end

@interface CWInterface : NSObject {
    NSString *_name;
}
@end

@implementation CWInterface
// there is one radio at most, pdwifi drives the first
+ (NSArray *)interfaceNames
{
    NSString *name = PDString(pdwifi_interface());
    return name ? @[ name ] : @[];
}
+ (instancetype)interface
{
    NSString *name = PDString(pdwifi_interface());
    return name ? [self interfaceWithName:name] : nil;
}
+ (instancetype)interfaceWithName:(NSString *)name { return [[[self alloc] initWithInterfaceName:name] autorelease]; }
- (instancetype)init { return [self initWithInterfaceName:nil]; }
- (instancetype)initWithInterfaceName:(NSString *)name
{
    if ((self = [super init]) != nil)
        _name = name ? [name copy] : [PDString(pdwifi_interface()) retain];
    return self;
}
- (void)dealloc
{
    [_name release];
    [super dealloc];
}

- (BOOL)_pdPresent
{
    const char *name = pdwifi_interface();
    return name != NULL && [_name isEqualToString:PDString(name)];
}
- (BOOL)_pdJoined:(pdwifi_network *)network { return [self _pdPresent] && pdwifi_current(network); }

- (NSString *)interfaceName { return _name; }
- (BOOL)powerOn { return [self _pdPresent] && pdwifi_power(); }
- (BOOL)serviceActive
{
    pdwifi_network n;
    return [self _pdJoined:&n];
}
- (NSString *)ssid
{
    pdwifi_network n;
    return [self _pdJoined:&n] ? PDString(n.ssid) : nil;
}
- (NSData *)ssidData
{
    pdwifi_network n;
    return [self _pdJoined:&n] ? [NSData dataWithBytes:n.ssid length:strlen(n.ssid)] : nil;
}
- (NSString *)bssid
{
    pdwifi_network n;
    return [self _pdJoined:&n] ? PDAddress(n.bssid) : nil;
}
- (NSInteger)security
{
    pdwifi_network n, seen[PDWIFI_MAX_NETWORKS];
    if (![self _pdJoined:&n])
        return kCWSecurityUnknown;
    // the link does not report its security, the last scan does
    int count = pdwifi_scan_results(seen, PDWIFI_MAX_NETWORKS);
    for (int i = 0; i < count; i++) {
        if (strcmp(seen[i].ssid, n.ssid) == 0)
            return PDSecurity(&seen[i]);
    }
    return PDSecurity(&n);
}
- (NSString *)countryCode { return nil; }
- (NSString *)hardwareAddress
{
    uint8_t mac[6];
    return [self _pdPresent] && pdwifi_hwaddr(mac) ? PDAddress(mac) : nil;
}
- (NSInteger)rssiValue
{
    pdwifi_network n;
    return [self _pdJoined:&n] ? n.rssi : 0;
}
// the driver interface has no noise, rate, power or mode yet
- (NSInteger)noiseMeasurement { return 0; }
- (double)transmitRate { return 0; }
- (NSInteger)transmitPower { return 0; }
- (NSInteger)activePHYMode { return 0; }
- (NSInteger)interfaceMode
{
    pdwifi_network n;
    return [self _pdJoined:&n] ? kCWInterfaceModeStation : 0;
}
- (id)wlanChannel
{
    pdwifi_network n;
    return [self _pdJoined:&n] && n.channel ? [[[CWChannel alloc] initWithNumber:n.channel] autorelease] : nil;
}
- (NSSet *)supportedWLANChannels { return nil; }
- (id)configuration { return nil; }

static BOOL PDNoRadio(NSError **error)
{
    if (error != NULL)
        *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:ENXIO userInfo:nil];
    return NO;
}

static BOOL PDResult(pdwifi_result result, NSError **error)
{
    if (result == PDWIFI_OK)
        return YES;
    if (result == PDWIFI_NO_HARDWARE)
        return PDNoRadio(error);
    if (error != NULL) {
        *error = [NSError errorWithDomain:@"com.apple.coreWLAN.error" code:result == PDWIFI_TIMEOUT ? kCWTimeoutErr : kCWUnknownErr
                                 userInfo:@{ NSLocalizedDescriptionKey : PDString(pdwifi_message(result)) }];
    }
    return NO;
}

static NSSet *PDNetworks(const pdwifi_network *found, int count, NSData *ssid)
{
    NSMutableSet *networks = [NSMutableSet set];
    for (int i = 0; i < count; i++) {
        CWNetwork *network = [[[CWNetwork alloc] initWithNetwork:&found[i]] autorelease];
        if (ssid == nil || [[network ssidData] isEqualToData:ssid])
            [networks addObject:network];
    }
    return networks;
}

- (NSSet *)cachedScanResults
{
    pdwifi_network found[PDWIFI_MAX_NETWORKS];
    if (![self _pdPresent])
        return nil;
    return PDNetworks(found, pdwifi_scan_results(found, PDWIFI_MAX_NETWORKS), nil);
}
- (NSSet *)scanForNetworksWithName:(NSString *)name error:(NSError **)error
{
    return [self scanForNetworksWithSSID:[name dataUsingEncoding:NSUTF8StringEncoding] error:error];
}
- (NSSet *)scanForNetworksWithSSID:(NSData *)ssid error:(NSError **)error
{
    pdwifi_network found[PDWIFI_MAX_NETWORKS];
    int count;

    if (![self _pdPresent]) {
        PDNoRadio(error);
        return nil;
    }
    if (!pdwifi_power()) {
        PDResult(PDWIFI_OFF, error);
        return nil;
    }
    // one scan or join at a time, they retune the one radio
    @synchronized([CWInterface class]) {
        count = pdwifi_scan(found, PDWIFI_MAX_NETWORKS);
    }
    // a radio that is joining does not scan, what it saw last stands in
    if (count == 0)
        count = pdwifi_scan_results(found, PDWIFI_MAX_NETWORKS);
    return PDNetworks(found, count, ssid);
}
- (BOOL)setPower:(BOOL)power error:(NSError **)error
{
    return [self _pdPresent] ? PDResult(pdwifi_set_power(power), error) : PDNoRadio(error);
}
- (BOOL)associateToNetwork:(CWNetwork *)network password:(NSString *)password error:(NSError **)error
{
    pdwifi_result result;

    if (![self _pdPresent])
        return PDNoRadio(error);
    if ([[network ssid] length] == 0) {
        if (error != NULL)
            *error = [NSError errorWithDomain:@"com.apple.coreWLAN.error" code:kCWInvalidParameterErr userInfo:nil];
        return NO;
    }
    @synchronized([CWInterface class]) {
        // remembering a network is the user's choice, made in the Wi-Fi menu
        result = pdwifi_join([[network ssid] UTF8String], [password length] ? [password UTF8String] : NULL, 0);
    }
    return PDResult(result, error);
}
- (void)disassociate
{
    if ([self _pdPresent])
        pdwifi_leave();
}
@end

// CWEventType's values
enum { PDEventPower = 1, PDEventSSID = 2, PDEventBSSID = 3, PDEventLink = 5, PDEventScanCache = 8, PDEventLast = 11 };

// CWEventDelegate, all of it optional
@interface NSObject (PDWiFiEvents)
- (void)powerStateDidChangeForWiFiInterfaceWithName:(NSString *)name;
- (void)ssidDidChangeForWiFiInterfaceWithName:(NSString *)name;
- (void)bssidDidChangeForWiFiInterfaceWithName:(NSString *)name;
- (void)linkDidChangeForWiFiInterfaceWithName:(NSString *)name;
- (void)scanCacheUpdatedForWiFiInterfaceWithName:(NSString *)name;
@end

// notify(3) from libSystem, the Wi-Fi menu and wifiutil post the name after each change they make
extern uint32_t notify_register_dispatch(const char *name, int *out_token, dispatch_queue_t queue, void (^handler)(int token));
extern uint32_t notify_cancel(int token);

@interface CWWiFiClient : NSObject {
    id _delegate;
@private
    unsigned _events; // a bit for each type that is monitored
    int _token;
    BOOL _power;
    NSString *_ssid;
    NSString *_bssid;
}
@end

@implementation CWWiFiClient
+ (instancetype)sharedWiFiClient
{
    static CWWiFiClient *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[CWWiFiClient alloc] init]; });
    return shared;
}
+ (NSArray *)interfaceNames { return [CWInterface interfaceNames]; }
- (id)interface { return [CWInterface interface]; }
- (id)interfaceWithName:(NSString *)name
{
    if (name == nil)
        return [self interface];
    return [[CWInterface interfaceNames] containsObject:name] ? [CWInterface interfaceWithName:name] : nil;
}
- (NSArray *)interfaces
{
    CWInterface *interface = [CWInterface interface];
    return interface ? @[ interface ] : @[];
}
- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }

- (void)_pdRemember:(CWInterface *)interface
{
    _power = [interface powerOn];
    [_ssid release];
    _ssid = [[interface ssid] copy];
    [_bssid release];
    _bssid = [[interface bssid] copy];
}

- (void)_pdTell:(SEL)selector type:(int)type name:(NSString *)name
{
    if ((_events & (1u << type)) && [_delegate respondsToSelector:selector])
        [_delegate performSelector:selector withObject:name];
}

// the name says that something changed, what it was is found by comparing
- (void)_pdChanged
{
    CWInterface *interface = [CWInterface interface];
    NSString *name = [interface interfaceName], *oldSSID = [[_ssid retain] autorelease], *oldBSSID = [[_bssid retain] autorelease];
    BOOL oldPower = _power;

    if (name == nil)
        return;
    [self _pdRemember:interface];
    if (_power != oldPower)
        [self _pdTell:@selector(powerStateDidChangeForWiFiInterfaceWithName:) type:PDEventPower name:name];
    if ((_ssid == nil) != (oldSSID == nil))
        [self _pdTell:@selector(linkDidChangeForWiFiInterfaceWithName:) type:PDEventLink name:name];
    if (_ssid != oldSSID && ![_ssid isEqual:oldSSID])
        [self _pdTell:@selector(ssidDidChangeForWiFiInterfaceWithName:) type:PDEventSSID name:name];
    if (_bssid != oldBSSID && ![_bssid isEqual:oldBSSID])
        [self _pdTell:@selector(bssidDidChangeForWiFiInterfaceWithName:) type:PDEventBSSID name:name];
    [self _pdTell:@selector(scanCacheUpdatedForWiFiInterfaceWithName:) type:PDEventScanCache name:name];
}

- (BOOL)startMonitoringEventWithType:(NSInteger)type error:(NSError **)error
{
    if (type <= 0 || type > PDEventLast) {
        if (error != NULL)
            *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:EINVAL userInfo:nil];
        return NO;
    }
    if (_events == 0) {
        [self _pdRemember:[CWInterface interface]];
        if (notify_register_dispatch("org.puredarwin.wifi.changed", &_token, dispatch_get_main_queue(), ^(int token) { [self _pdChanged]; }) != 0) {
            if (error != NULL)
                *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:EIO userInfo:nil];
            return NO;
        }
    }
    _events |= 1u << type;
    return YES;
}

- (BOOL)stopMonitoringEventWithType:(NSInteger)type error:(NSError **)error
{
    unsigned left = type > 0 && type <= PDEventLast ? _events & ~(1u << type) : _events;

    if (_events != 0 && left == 0)
        notify_cancel(_token);
    _events = left;
    return YES;
}

- (BOOL)stopMonitoringAllEventsAndReturnError:(NSError **)error
{
    if (_events != 0)
        notify_cancel(_token);
    _events = 0;
    return YES;
}
@end

NSString *const kCWSSIDDidChangeNotification = @"SSID_CHANGED_NOTIFICATION";
NSString *const kCWScanKeyMerge = @"SCAN_MERGE";
