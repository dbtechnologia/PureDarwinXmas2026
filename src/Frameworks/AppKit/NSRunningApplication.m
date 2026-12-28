// NSRunningApplication.m - a running process seen as an application
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSRunningApplication.h>
#import <AppKit/NSWorkspace.h>
#import <AppKit/NSImage.h>
#import <Foundation/Foundation.h>
#include <errno.h>
#include <libproc.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

// the bundle that holds an executable at X.app/Contents/MacOS/X, nil for a bare tool
static NSString *bundlePathForExecutable(NSString *executable)
{
    NSString *macos = [executable stringByDeletingLastPathComponent];
    NSString *contents = [macos stringByDeletingLastPathComponent];

    if (![[macos lastPathComponent] isEqualToString:@"MacOS"] || ![[contents lastPathComponent] isEqualToString:@"Contents"])
        return nil;
    return [contents stringByDeletingLastPathComponent];
}

static NSString *executablePathForPid(pid_t pid)
{
    char path[PROC_PIDPATHINFO_MAXSIZE];

    if (proc_pidpath(pid, path, sizeof(path)) <= 0)
        return nil;
    return [NSString stringWithUTF8String:path];
}

// the process start time, from the kernel's proc table
static NSDate *launchDateForPid(pid_t pid)
{
#if defined(__EMSCRIPTEN__)
    // a page has no process table to ask
    (void)pid;
    return nil;
#else
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, pid };
    struct kinfo_proc info;
    size_t len = sizeof(info);

    if (sysctl(mib, 4, &info, &len, NULL, 0) != 0 || len == 0)
        return nil;
    return [NSDate dateWithTimeIntervalSince1970:info.kp_proc.p_starttime.tv_sec + info.kp_proc.p_starttime.tv_usec / 1e6];
#endif
}

#if defined(__APPLE__)
// notify(3) from libSystem. The names and bits are NSApplication.m's, every AppKit application has a name of its own
// whose state holds what it tells about itself and, while one is on its way, a command
extern uint32_t notify_register_check(const char *name, int *out_token);
extern uint32_t notify_set_state(int token, uint64_t state64);
extern uint32_t notify_get_state(int token, uint64_t *state64);
extern uint32_t notify_post(const char *name);
extern uint32_t notify_cancel(int token);

static uint64_t notifyState(const char *name)
{
    uint64_t state = 0;
    int token;

    if (notify_register_check(name, &token) != 0)
        return 0;
    notify_get_state(token, &state);
    notify_cancel(token);
    return state;
}
#endif

enum { PDCommandActivate = 1, PDCommandHide, PDCommandUnhide, PDCommandQuit, PDStateListening = 0x100, PDStateHidden = 0x200, PDStatePolicyShift = 10 };

static uint64_t applicationState(pid_t pid)
{
#if defined(__APPLE__)
    char name[64];

    snprintf(name, sizeof(name), "org.puredarwin.appkit.app.%d", pid);
    return notifyState(name);
#else
    return 0;
#endif
}

// NO when the process is not an AppKit application that takes commands
static BOOL sendCommand(pid_t pid, uint64_t command)
{
#if defined(__APPLE__)
    char name[64];
    uint64_t state = 0;
    BOOL sent = NO;
    int token;

    snprintf(name, sizeof(name), "org.puredarwin.appkit.app.%d", pid);
    if (notify_register_check(name, &token) != 0)
        return NO;
    if (notify_get_state(token, &state) == 0 && (state & PDStateListening))
        sent = notify_set_state(token, (state & ~(uint64_t)0xFF) | command) == 0 && notify_post(name) == 0;
    notify_cancel(token);
    return sent;
#else
    return NO;
#endif
}

@implementation NSRunningApplication

@synthesize processIdentifier = _pid;

// the bundle is known when we started the process ourselves. It cannot be told from the process when the bundle's
// executable is a script, the process is then the script's shell
- (instancetype)_initWithPid:(pid_t)pid bundlePath:(NSString *)launchedPath
{
    NSString *executable = launchedPath ? [[NSBundle bundleWithPath:launchedPath] executablePath] : executablePathForPid(pid);
    NSString *bundlePath;
    NSBundle *bundle;

    if (executable == nil) {
        [self release];
        return nil;
    }
    if ((self = [super init]) == nil)
        return nil;
    _pid = pid;
    _executableURL = [[NSURL fileURLWithPath:executable] retain];
    bundlePath = launchedPath ?: bundlePathForExecutable(executable);
    bundle = bundlePath ? [NSBundle bundleWithPath:bundlePath] : nil;
    if (bundle != nil) {
        _bundleURL = [[NSURL fileURLWithPath:bundlePath] retain];
        _bundleIdentifier = [[bundle bundleIdentifier] copy];
        _localizedName = [([bundle objectForInfoDictionaryKey:@"CFBundleDisplayName"] ?: [bundle objectForInfoDictionaryKey:@"CFBundleName"]) copy];
    }
    if (_localizedName == nil)
        _localizedName = [(bundlePath ? [[bundlePath lastPathComponent] stringByDeletingPathExtension] : [executable lastPathComponent]) copy];
    _launchDate = [launchDateForPid(pid) retain];
    return self;
}

- (void)dealloc
{
    [_bundleIdentifier release];
    [_bundleURL release];
    [_executableURL release];
    [_localizedName release];
    [_launchDate release];
    [super dealloc];
}

+ (NSRunningApplication *)currentApplication
{
    static NSRunningApplication *current;

    if (current == nil)
        current = [[self alloc] _initWithPid:getpid() bundlePath:nil];
    return current;
}

+ (instancetype)runningApplicationWithProcessIdentifier:(pid_t)pid
{
    if (pid == getpid())
        return [self currentApplication];
    return [[[self alloc] _initWithPid:pid bundlePath:nil] autorelease];
}

+ (NSRunningApplication *)_applicationWithProcessIdentifier:(pid_t)pid launchedFrom:(NSURL *)bundleURL
{
    return pid > 0 ? [[[self alloc] _initWithPid:pid bundlePath:[bundleURL path]] autorelease] : nil;
}

// every process whose bundle has this identifier, by walking the process list
+ (NSArray *)runningApplicationsWithBundleIdentifier:(NSString *)bundleIdentifier
{
    NSMutableArray *result = [NSMutableArray array];
    int count = proc_listallpids(NULL, 0);
    pid_t *pids;

    if (count <= 0 || bundleIdentifier == nil)
        return result;
    pids = calloc((size_t)count + 16, sizeof(pid_t));
    count = proc_listallpids(pids, (int)(((size_t)count + 16) * sizeof(pid_t)));
    for (int i = 0; i < count; i++) {
        NSString *executable = executablePathForPid(pids[i]);
        NSString *bundlePath = executable ? bundlePathForExecutable(executable) : nil;

        if (bundlePath && [[[NSBundle bundleWithPath:bundlePath] bundleIdentifier] isEqualToString:bundleIdentifier]) {
            NSRunningApplication *app = [self runningApplicationWithProcessIdentifier:pids[i]];
            if (app != nil)
                [result addObject:app];
        }
    }
    free(pids);
    return result;
}

+ (void)terminateAutomaticallyTerminableApplications
{
}

- (NSString *)bundleIdentifier
{
    return _bundleIdentifier;
}

- (NSURL *)bundleURL
{
    return _bundleURL;
}

- (NSURL *)executableURL
{
    return _executableURL;
}

// a name the process gave itself comes before its bundle's. The kernel starts with the executable's
- (NSString *)localizedName
{
#if !defined(__EMSCRIPTEN__)
    char name[2 * MAXCOMLEN + 1] = "";
    const char *file = [[[_executableURL path] lastPathComponent] UTF8String];

    if (proc_name(_pid, name, sizeof(name)) > 0 && name[0] != 0 && file != NULL && strncmp(name, file, 2 * MAXCOMLEN - 1) != 0) {
        NSString *given = [NSString stringWithUTF8String:name];

        if (given != nil)
            return given;
    }
#endif
    return _localizedName;
}

- (NSDate *)launchDate
{
    return _launchDate;
}

- (NSImage *)icon
{
    return [[NSWorkspace sharedWorkspace] iconForFile:[(_bundleURL ?: _executableURL) path]];
}

- (NSInteger)executableArchitecture
{
#if defined(__x86_64__)
    return 0x01000007;
#else
    return 0x0100000c;
#endif
}

- (BOOL)_isSelf
{
    return _pid == getpid();
}

- (NSApplicationActivationPolicy)activationPolicy
{
    if ([self _isSelf] && NSApp != nil)
        return [NSApp activationPolicy];
    uint64_t state = applicationState(_pid);
    if (state & PDStateListening)
        return (NSApplicationActivationPolicy)((state >> PDStatePolicyShift) & 3);
    return _bundleURL ? NSApplicationActivationPolicyRegular : NSApplicationActivationPolicyProhibited;
}

// the process that said it is active last, 0 when it has left
+ (pid_t)_pdActivePid
{
    if ([NSApp isActive])
        return getpid();
#if defined(__APPLE__)
    pid_t pid = (pid_t)notifyState("org.puredarwin.appkit.active");

    return pid > 0 && pid != getpid() && (kill(pid, 0) == 0 || errno == EPERM) ? pid : 0;
#else
    return 0;
#endif
}

- (BOOL)isActive
{
    return [[self class] _pdActivePid] == _pid;
}

- (BOOL)isHidden
{
    if ([self _isSelf])
        return [NSApp isHidden];
    return (applicationState(_pid) & PDStateHidden) != 0;
}

- (BOOL)isTerminated
{
    return kill(_pid, 0) != 0 && errno == ESRCH;
}

- (BOOL)isFinishedLaunching
{
    return [self _isSelf] ? [NSApp isRunning] : ![self isTerminated];
}

- (BOOL)ownsMenuBar
{
    return [self isActive];
}

// another application raises its own windows when it is asked to
- (BOOL)activateWithOptions:(NSApplicationActivationOptions)options
{
    if (![self _isSelf])
        return sendCommand(_pid, PDCommandActivate);
    [NSApp activateIgnoringOtherApps:(options & NSApplicationActivateIgnoringOtherApps) != 0];
    return YES;
}

- (BOOL)activateFromApplication:(NSRunningApplication *)application options:(NSApplicationActivationOptions)options
{
    return [self activateWithOptions:options];
}

- (BOOL)activate
{
    return [self activateWithOptions:NSApplicationActivateIgnoringOtherApps];
}

- (BOOL)hide
{
    if (![self _isSelf])
        return sendCommand(_pid, PDCommandHide);
    [NSApp hide:nil];
    return YES;
}

- (BOOL)unhide
{
    if (![self _isSelf])
        return sendCommand(_pid, PDCommandUnhide);
    [NSApp unhide:nil];
    return YES;
}

- (BOOL)terminate
{
    if ([self _isSelf]) {
        [NSApp terminate:nil];
        return YES;
    }
    // as if its Quit item was picked, so it can ask about unsaved documents
    return sendCommand(_pid, PDCommandQuit) || kill(_pid, SIGTERM) == 0;
}

- (BOOL)forceTerminate
{
    return kill(_pid, SIGKILL) == 0;
}

- (NSUInteger)hash
{
    return (NSUInteger)_pid;
}

- (BOOL)isEqual:(id)other
{
    return [other isKindOfClass:[NSRunningApplication class]] && [(NSRunningApplication *)other processIdentifier] == _pid;
}

@end
