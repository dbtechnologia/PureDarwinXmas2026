// FinderJobs.m - copies, moves and removals in the background, with a window to follow and cancel them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// /Applications belongs to root. What a user cannot do there, an administrator can allow: Finder asks
// (Authorization, the dialog pdauthd shows, no password in this process) and the root install helper does the
// copy or the removal, inside /Applications only. One session per job, so one dialog per job.

#import "FinderJobs.h"
#import "FinderView.h"
#include "pdai.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define PANEL_W 380
#define PANEL_H 116
#define COPY_BUFFER (256 * 1024)

BOOL FinderNeedsHelper(NSString *folder)
{
    return pdai_needs_helper([folder fileSystemRepresentation]) != 0;
}

unsigned long long FinderSizeOfPath(NSString *path)
{
    NSFileManager *fm = [[[NSFileManager alloc] init] autorelease];
    struct stat st;
    unsigned long long total;

    if (lstat([path fileSystemRepresentation], &st) != 0)
        return 0;
    total = (unsigned long long)st.st_size;
    if (S_ISDIR(st.st_mode)) {
        for (NSString *child in [fm contentsOfDirectoryAtPath:path error:NULL])
            total += FinderSizeOfPath([path stringByAppendingPathComponent:child]);
    }
    return total;
}

NSString *FinderByteString(unsigned long long n)
{
    if (n < 1000 * 1000)
        return [NSString stringWithFormat:NSLocalizedString(@"%llu KB", @""), (n + 999) / 1000];
    if (n < 1000ULL * 1000 * 1000)
        return [NSString stringWithFormat:NSLocalizedString(@"%.1f MB", @""), n / 1e6];
    return [NSString stringWithFormat:NSLocalizedString(@"%.2f GB", @""), n / 1e9];
}

@interface FinderJob () {
    NSArray *_sources, *_dests;
    NSString *_message;
    NSWindow *_window;
    NSPanel *_panel;
    NSProgressIndicator *_bar;
    NSTextField *_detail;
    NSButton *_cancel;
    NSTimer *_timer;
    FinderJobDone _done;
    pdai_session *_session;
    NSString *_helperTemp;
    BOOL _move, _helper, _helperCopying, _committed, _finished;
    volatile BOOL _cancelled;
    volatile unsigned long long _copied, _total;
}
@end

@implementation FinderJob

// a job keeps itself until it is over
- (instancetype)initWithSources:(NSArray *)sources dests:(NSArray *)dests message:(NSString *)message window:(NSWindow *)window
                           done:(FinderJobDone)done
{
    if ((self = [super init]) == nil)
        return nil;
    _sources = [sources copy];
    _dests = [dests copy];
    _message = [message copy];
    _window = [window retain];
    _done = [done copy];
    _helper = FinderNeedsHelper([[(dests ?: sources) firstObject] stringByDeletingLastPathComponent]);
    return self;
}

- (void)dealloc
{
    [_sources release];
    [_dests release];
    [_message release];
    [_window release];
    [_panel release];
    [_helperTemp release];
    [_done release];
    [super dealloc];
}

// ---- the window ----

// small jobs are over before a window would be worth its flicker
- (void)showPanel
{
    NSRect frame = NSMakeRect(0, 0, PANEL_W, PANEL_H);
    NSView *content;

    if (_finished || _panel != nil)
        return;
    if (_window != nil)
        frame.origin = NSMakePoint(floor(NSMidX([_window frame]) - PANEL_W / 2), floor(NSMaxY([_window frame]) - 60 - PANEL_H));
    _panel = [[NSPanel alloc] initWithContentRect:frame styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask
                                          backing:NSBackingStoreBuffered defer:NO];
    [_panel setTitle:_dests == nil ? NSLocalizedString(@"Delete", @"") : _move ? NSLocalizedString(@"Move", @"") : NSLocalizedString(@"Copy", @"")];
    [_panel setLevel:NSFloatingWindowLevel];
    [_panel setReleasedWhenClosed:NO];
    [_panel setDelegate:(id)self];
    content = [_panel contentView];
    [content addSubview:FinderLabel(_message, [NSFont systemFontOfSize:12], NSMakeRect(20, PANEL_H - 34, PANEL_W - 40, 18))];
    _bar = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(20, PANEL_H - 58, PANEL_W - 40, 16)] autorelease];
    [_bar setStyle:NSProgressIndicatorBarStyle];
    [_bar setIndeterminate:YES];
    [_bar setMinValue:0];
    [_bar setMaxValue:100];
    [content addSubview:_bar];
    _detail = FinderLabel(NSLocalizedString(@"Preparing…", @""), [NSFont systemFontOfSize:11], NSMakeRect(20, 20, PANEL_W - 140, 16));
    [content addSubview:_detail];
    _cancel = [[[NSButton alloc] initWithFrame:NSMakeRect(PANEL_W - 110, 14, 90, 28)] autorelease];
    [_cancel setTitle:NSLocalizedString(@"Cancel", @"")];
    [_cancel setBezelStyle:NSRoundedBezelStyle];
    [_cancel setKeyEquivalent:@"\e"];
    [_cancel setTarget:self];
    [_cancel setAction:@selector(cancel:)];
    [_cancel setEnabled:!_cancelled];
    [content addSubview:_cancel];
    _timer = [NSTimer scheduledTimerWithTimeInterval:0.5 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
    [_panel orderFront:nil];
}

- (void)tick:(NSTimer *)timer
{
    unsigned long long done = _copied, total = _total;
    NSString *temp;

    if (total == 0 || _cancelled)
        return;
    // the helper builds in a hidden folder next to the final name, its size is what there is to see of it
    @synchronized (self) {
        temp = [[_helperTemp retain] autorelease];
    }
    if (temp != nil)
        done += FinderSizeOfPath(temp);
    done = MIN(done, total);
    [_bar setIndeterminate:NO];
    [_bar setDoubleValue:100.0 * done / total];
    [_detail setStringValue:[NSString stringWithFormat:NSLocalizedString(@"%@ of %@", @""), FinderByteString(done), FinderByteString(total)]];
}

- (void)cancel:(id)sender
{
    @synchronized (self) {
        // once a move removes the originals it goes through
        if (_cancelled || _committed)
            return;
        _cancelled = YES;
        if (_helperCopying)
            pdai_cancel(_session);
    }
    [_cancel setEnabled:NO];
    [_bar setIndeterminate:YES];
    [_detail setStringValue:NSLocalizedString(@"Cancelling…", @"")];
}

// the red light cancels, the window goes once everything is back as it was
- (BOOL)windowShouldClose:(id)sender
{
    [self cancel:sender];
    return NO;
}

// ---- the helper ----

- (int)openSession
{
    int err = 0;

    if (_session == NULL)
        err = pdai_open(&_session);
    // the answer to a password dialog, not an error
    if (err == ECANCELED)
        _cancelled = YES;
    return err;
}

- (void)closeSession
{
    @synchronized (self) {
        if (_session != NULL)
            pdai_close(_session);
        _session = NULL;
    }
}

// dest nil removes path
- (int)helper:(NSString *)path to:(NSString *)dest
{
    int err = 0;

    for (int tries = 0; tries < 2; tries++) {
        if ((err = [self openSession]) != 0)
            break;
        if (dest == nil) {
            err = pdai_remove(_session, [path fileSystemRepresentation]);
        } else {
            char temp[PATH_MAX];

            pdai_temp_path([dest fileSystemRepresentation], temp, sizeof(temp));
            @synchronized (self) {
                if (_cancelled)
                    return ECANCELED;
                _helperCopying = YES;
                _helperTemp = [[NSString alloc] initWithUTF8String:temp];
            }
            err = pdai_copy(_session, [path fileSystemRepresentation], [dest fileSystemRepresentation]);
            @synchronized (self) {
                _helperCopying = NO;
                [_helperTemp release];
                _helperTemp = nil;
            }
        }
        // a grant is good for a few minutes: when it ran out, ask again once
        if (err != EAUTH)
            break;
        [self closeSession];
    }
    return err;
}

// ---- the copy ----

- (int)copyData:(int)in to:(int)out
{
    char *buffer = malloc(COPY_BUFFER);
    int err = buffer == NULL ? ENOMEM : 0;

    while (err == 0) {
        ssize_t got = _cancelled ? -1 : read(in, buffer, COPY_BUFFER);

        if (_cancelled) {
            err = ECANCELED;
        } else if (got < 0) {
            err = errno == EINTR ? 0 : errno;
        } else if (got == 0) {
            break;
        }
        for (ssize_t off = 0; err == 0 && off < got;) {
            ssize_t put = write(out, buffer + off, (size_t)(got - off));

            if (put < 0 && errno != EINTR)
                err = errno;
            else if (put > 0)
                off += put, _copied += (unsigned long long)put;
        }
    }
    free(buffer);
    return err;
}

// a file, a link or a folder with what is in it. Folders get their own mode last, a read-only one is filled first
- (int)copyItem:(const char *)from to:(const char *)to
{
    struct stat st;
    struct timeval times[2];
    int err = 0;

    if (_cancelled)
        return ECANCELED;
    if (lstat(from, &st) != 0)
        return errno;
    times[0] = (struct timeval){ st.st_atimespec.tv_sec, (int)(st.st_atimespec.tv_nsec / 1000) };
    times[1] = (struct timeval){ st.st_mtimespec.tv_sec, (int)(st.st_mtimespec.tv_nsec / 1000) };
    if (S_ISLNK(st.st_mode)) {
        char target[PATH_MAX];
        ssize_t n = readlink(from, target, sizeof(target) - 1);

        if (n < 0)
            return errno;
        target[n] = '\0';
        return symlink(target, to) == 0 ? 0 : errno;
    }
    if (S_ISREG(st.st_mode)) {
        int in = open(from, O_RDONLY | O_CLOEXEC), out;

        if (in < 0)
            return errno;
        if ((out = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)) < 0) {
            err = errno;
            close(in);
            return err;
        }
        err = [self copyData:in to:out];
        // a FAT disk keeps no modes, that is no reason to fail
        fchmod(out, st.st_mode & 07777);
        if (close(out) != 0 && err == 0)
            err = errno;
        close(in);
        if (err == 0)
            utimes(to, times);
        return err;
    }
    // a device, a socket or a pipe has nothing to copy
    if (!S_ISDIR(st.st_mode))
        return ENOTSUP;
    if (mkdir(to, 0700) != 0)
        return errno;

    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSFileManager *fm = [[[NSFileManager alloc] init] autorelease];
    NSString *folder = [fm stringWithFileSystemRepresentation:from length:strlen(from)];
    NSString *into = [fm stringWithFileSystemRepresentation:to length:strlen(to)];
    NSError *error = nil;
    NSArray *names = [fm contentsOfDirectoryAtPath:folder error:&error];

    if (names == nil)
        err = [[error domain] isEqualToString:NSPOSIXErrorDomain] ? (int)[error code] : EIO;
    for (NSString *name in names) {
        if ((err = [self copyItem:[[folder stringByAppendingPathComponent:name] fileSystemRepresentation]
                               to:[[into stringByAppendingPathComponent:name] fileSystemRepresentation]]) != 0)
            break;
    }
    [pool release];
    chmod(to, st.st_mode & 07777);
    if (err == 0)
        utimes(to, times);
    return err;
}

// a copy taken back. Its folders may be read-only already, so they are opened up on the way
static void discard(NSString *path)
{
    NSFileManager *fm = [[[NSFileManager alloc] init] autorelease];
    struct stat st;

    if (lstat([path fileSystemRepresentation], &st) != 0)
        return;
    if (S_ISDIR(st.st_mode)) {
        chmod([path fileSystemRepresentation], 0700);
        for (NSString *name in [fm contentsOfDirectoryAtPath:path error:NULL])
            discard([path stringByAppendingPathComponent:name]);
        rmdir([path fileSystemRepresentation]);
    } else {
        unlink([path fileSystemRepresentation]);
    }
}

- (void)finish:(NSArray *)finished failed:(NSString *)failed error:(int)err
{
    [self closeSession];
    dispatch_async(dispatch_get_main_queue(), ^{
        _finished = YES;
        [_timer invalidate];
        _timer = nil;
        [_panel setDelegate:nil];
        [_panel orderOut:nil];
        _done(finished, failed, failed != nil ? [NSError errorWithDomain:NSPOSIXErrorDomain code:err userInfo:nil] : nil);
        [self release];
    });
}

- (void)panelSoon
{
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 400 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        [self showPanel];
    });
}

// the password comes first: while that dialog is up there is nothing to follow yet
- (BOOL)begin
{
    int err = _helper ? [self openSession] : 0;

    if (err != 0) {
        [self finish:@[] failed:_cancelled ? nil : _sources[0] error:err];
        return NO;
    }
    [self panelSoon];
    return YES;
}

- (void)runCopy
{
    NSMutableArray *made = [NSMutableArray array];
    NSString *failed = nil;
    int err = 0;

    if (![self begin])
        return;
    for (NSString *source in _sources)
        _total += FinderSizeOfPath(source);
    for (NSUInteger i = 0; i < [_sources count]; i++) {
        NSString *source = _sources[i], *dest = _dests[i];
        struct stat st;

        // what turned up there meanwhile is somebody else's
        if (lstat([dest fileSystemRepresentation], &st) == 0) {
            failed = source;
            err = EEXIST;
            break;
        }
        err = _helper ? [self helper:source to:dest]
                      : [self copyItem:[source fileSystemRepresentation] to:[dest fileSystemRepresentation]];
        if (err != 0) {
            failed = source;
            // a half-written copy is worse than none, the helper leaves nothing of its own
            if (!_helper)
                discard(dest);
            break;
        }
        [made addObject:dest];
        if (_helper)
            _copied += FinderSizeOfPath(dest);
    }
    @synchronized (self) {
        _committed = !_cancelled;
    }
    if (_cancelled) {
        failed = nil;
        for (NSString *dest in made) {
            if (_helper)
                [self helper:dest to:nil];
            else
                discard(dest);
        }
        [made removeAllObjects];
    } else if (_move) {
        NSFileManager *fm = [[[NSFileManager alloc] init] autorelease];

        dispatch_async(dispatch_get_main_queue(), ^{ [_cancel setEnabled:NO]; });
        for (NSUInteger i = 0; i < [made count]; i++) {
            NSError *error = nil;

            if (![fm removeItemAtPath:_sources[i] error:&error] && failed == nil) {
                failed = _sources[i];
                err = [[error domain] isEqualToString:NSPOSIXErrorDomain] ? (int)[error code] : EIO;
            }
        }
    }
    [self finish:made failed:failed error:err];
}

- (void)runRemove
{
    NSFileManager *fm = [[[NSFileManager alloc] init] autorelease];
    NSMutableArray *gone = [NSMutableArray array];
    NSString *failed = nil;
    int err = 0;

    if (![self begin])
        return;
    for (NSString *path in _sources) {
        NSError *error = nil;

        if (_cancelled)
            break;
        if (_helper)
            err = [self helper:path to:nil];
        else if (![fm removeItemAtPath:path error:&error])
            err = [[error domain] isEqualToString:NSPOSIXErrorDomain] ? (int)[error code] : EIO;
        if (err != 0) {
            failed = _cancelled ? nil : path;
            break;
        }
        [gone addObject:path];
    }
    [self finish:gone failed:failed error:err];
}

static void inBackground(void (^work)(void))
{
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

        work();
        [pool release];
    });
}

+ (void)copy:(NSArray *)sources to:(NSArray *)dests move:(BOOL)move message:(NSString *)message window:(NSWindow *)window
        done:(FinderJobDone)done
{
    FinderJob *job = [[self alloc] initWithSources:sources dests:dests message:message window:window done:done];

    job->_move = move;
    inBackground(^{ [job runCopy]; });
}

+ (void)remove:(NSArray *)paths window:(NSWindow *)window done:(FinderJobDone)done
{
    NSString *message = [paths count] == 1
        ? [NSString stringWithFormat:NSLocalizedString(@"Deleting “%@”", @""), [[paths firstObject] lastPathComponent]]
        : [NSString stringWithFormat:NSLocalizedString(@"Deleting %lu items", @""), (unsigned long)[paths count]];
    FinderJob *job = [[self alloc] initWithSources:paths dests:nil message:message window:window done:done];

    inBackground(^{ [job runRemove]; });
}

@end
