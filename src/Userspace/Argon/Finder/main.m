/*
 * main.m - Finder: browse folders and open apps.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <AppKit/AppKit.h>
#import "FinderView.h"
#import "FinderJobs.h"
#include <execinfo.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

// a crash prints its stack to stderr, the session log keeps it
static void crashed(int sig)
{
    void *frames[64];
    int n = backtrace(frames, 64);

    dprintf(STDERR_FILENO, "Finder: signal %d\n", sig);
    backtrace_symbols_fd(frames, n, STDERR_FILENO);
    signal(sig, SIG_DFL);
    raise(sig);
}

@interface FinderController : NSObject <FinderViewDelegate> {
    NSMutableArray *_windows;
    NSWindow *_desktop;
    NSPanel *_settings;
}
@end

@implementation FinderController

// the app quits with its last window, which macOS asks the delegate for
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app
{
    return _desktop == nil;
}

static NSMenuItem *addItem(NSMenu *menu, NSString *title, SEL action, NSString *key, NSUInteger mods)
{
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:key];

    if (mods != 0)
        [item setKeyEquivalentModifierMask:mods];
    [menu addItem:item];
    [item release];
    return item;
}

static NSMenu *addMenu(NSMenu *mainMenu, NSString *title)
{
    NSMenu *menu = [[NSMenu alloc] initWithTitle:title];

    [addItem(mainMenu, title, NULL, @"", 0) setSubmenu:menu];
    [menu release];
    return menu;
}

static void addDisabled(NSMenu *menu, NSString *title, NSString *key, NSUInteger mods)
{
    [addItem(menu, title, NULL, key, mods) setEnabled:NO];
}

- (void)buildMenu
{
    NSMenu *mainMenu = [[NSMenu alloc] initWithTitle:@"MainMenu"];
    NSString *home = NSHomeDirectory();
    NSUInteger cmd = NSCommandKeyMask, shift = NSCommandKeyMask | NSShiftKeyMask;

    NSMenu *app = addMenu(mainMenu, NSLocalizedString(@"Finder", @""));
    addItem(app, NSLocalizedString(@"About Finder", @""), @selector(orderFrontStandardAboutPanel:), @"", 0);
    [app addItem:[NSMenuItem separatorItem]];
    [addItem(app, NSLocalizedString(@"Settings…", @""), @selector(showSettings:), @",", 0) setTarget:self];
    [app addItem:[NSMenuItem separatorItem]];
    [addItem(app, NSLocalizedString(@"Empty Trash…", @""), @selector(emptyTrash:), @"\b", shift) setTarget:self];
    [app addItem:[NSMenuItem separatorItem]];
    addItem(app, NSLocalizedString(@"Quit Finder", @""), @selector(terminate:), @"q", 0);

    NSMenu *file = addMenu(mainMenu, NSLocalizedString(@"File", @""));
    [addItem(file, NSLocalizedString(@"New Finder Window", @""), @selector(newWindow:), @"n", 0) setTarget:self];
    addItem(file, NSLocalizedString(@"New Folder", @""), @selector(newFolder:), @"n", shift);
    [file addItem:[NSMenuItem separatorItem]];
    addItem(file, NSLocalizedString(@"Open", @""), @selector(openSelection:), @"o", 0);
    [file addItem:[NSMenuItem separatorItem]];
    addItem(file, NSLocalizedString(@"Get Info", @""), @selector(getInfo:), @"i", 0);
    addItem(file, NSLocalizedString(@"Rename…", @""), @selector(renameSelection:), @"", 0);
    addItem(file, NSLocalizedString(@"Duplicate", @""), @selector(duplicate:), @"d", 0);
    [file addItem:[NSMenuItem separatorItem]];
    addItem(file, NSLocalizedString(@"Move to Trash", @""), @selector(moveToTrash:), @"\b", 0);
    addItem(file, NSLocalizedString(@"Delete Immediately…", @""), @selector(deleteImmediately:), @"\b", cmd | NSAlternateKeyMask);
    addItem(file, NSLocalizedString(@"Put Back", @""), @selector(putBack:), @"", 0);
    [file addItem:[NSMenuItem separatorItem]];
    addItem(file, NSLocalizedString(@"Eject", @""), @selector(eject:), @"e", 0);
    [file addItem:[NSMenuItem separatorItem]];
    addItem(file, NSLocalizedString(@"Close Window", @""), @selector(performClose:), @"w", 0);

    NSMenu *edit = addMenu(mainMenu, NSLocalizedString(@"Edit", @""));
    addDisabled(edit, NSLocalizedString(@"Undo", @""), @"z", 0);
    [edit addItem:[NSMenuItem separatorItem]];
    addItem(edit, NSLocalizedString(@"Copy", @""), @selector(copy:), @"c", 0);
    addItem(edit, NSLocalizedString(@"Paste", @""), @selector(paste:), @"v", 0);
    addItem(edit, NSLocalizedString(@"Move Item Here", @""), @selector(moveItemsHere:), @"v", cmd | NSAlternateKeyMask);
    addItem(edit, NSLocalizedString(@"Select All", @""), @selector(selectAll:), @"a", 0);

    NSMenu *view = addMenu(mainMenu, NSLocalizedString(@"View", @""));
    [addItem(view, NSLocalizedString(@"as Icons", @""), @selector(changeView:), @"1", 0) setRepresentedObject:@NO];
    [addItem(view, NSLocalizedString(@"as List", @""), @selector(changeView:), @"2", 0) setRepresentedObject:@YES];
    FinderAddViewMenus(view, nil, NO);
    [view addItem:[NSMenuItem separatorItem]];
    addItem(view, NSLocalizedString(@"Hide Sidebar", @""), @selector(toggleSidebar:), @"s", cmd | NSControlKeyMask);
    [addItem(view, NSLocalizedString(@"Show Path Bar", @""), @selector(toggleOption:), @"p", cmd | NSAlternateKeyMask) setRepresentedObject:@"ShowPathBar"];
    [addItem(view, NSLocalizedString(@"Show Status Bar", @""), @selector(toggleOption:), @"/", 0) setRepresentedObject:@"ShowStatusBar"];
    [addItem(view, NSLocalizedString(@"Show Hidden Files", @""), @selector(toggleOption:), @".", shift) setRepresentedObject:@"ShowHiddenFiles"];

    NSMenu *go = addMenu(mainMenu, NSLocalizedString(@"Go", @""));
    addItem(go, NSLocalizedString(@"Back", @""), @selector(goBack:), @"[", 0);
    addItem(go, NSLocalizedString(@"Forward", @""), @selector(goForward:), @"]", 0);
    addItem(go, NSLocalizedString(@"Enclosing Folder", @""), @selector(goEnclosingFolder:), [NSString stringWithFormat:@"%C", (unichar)NSUpArrowFunctionKey], 0);
    [go addItem:[NSMenuItem separatorItem]];
    NSArray *places = @[
        @[ NSLocalizedString(@"Documents", @""), [home stringByAppendingPathComponent:@"Documents"], @"o" ],
        @[ NSLocalizedString(@"Desktop", @""), [home stringByAppendingPathComponent:@"Desktop"], @"d" ],
        @[ NSLocalizedString(@"Downloads", @""), [home stringByAppendingPathComponent:@"Downloads"], @"l" ],
        @[ NSLocalizedString(@"Home", @""), home, @"h" ],
        @[ NSLocalizedString(@"Computer", @""), @"/", @"c" ],
        @[ NSLocalizedString(@"Applications", @""), @"/Applications", @"a" ],
        @[ NSLocalizedString(@"Trash", @""), FinderTrashPath(), @"" ],
    ];
    for (NSArray *place in places) {
        NSUInteger mods = [place[0] isEqualToString:@"Downloads"] ? cmd | NSAlternateKeyMask : shift;

        [addItem(go, place[0], @selector(goToPlace:), place[2], mods) setRepresentedObject:place[1]];
    }

    NSMenu *window = addMenu(mainMenu, NSLocalizedString(@"Window", @""));
    addItem(window, NSLocalizedString(@"Minimize", @""), @selector(performMiniaturize:), @"m", 0);
    addItem(window, NSLocalizedString(@"Zoom", @""), @selector(performZoom:), @"", 0);

    NSMenu *help = addMenu(mainMenu, NSLocalizedString(@"Help", @""));
    addDisabled(help, NSLocalizedString(@"Finder Help", @""), @"", 0);

    [NSApp setMainMenu:mainMenu];
    [mainMenu release];
}

// the folders Finder's sidebar points at, made on first run like a new account's
- (void)makeHomeFolders
{
    NSString *home = NSHomeDirectory();

    for (NSString *name in @[ @"Desktop", @"Documents", @"Downloads" ])
        [[NSFileManager defaultManager] createDirectoryAtPath:[home stringByAppendingPathComponent:name]
                                  withIntermediateDirectories:YES attributes:nil error:NULL];
}

- (void)openWindowAtPath:(NSString *)path
{
    NSRect screen = [[NSScreen mainScreen] visibleFrame];
    NSRect frame = NSMakeRect(0, 0, MIN(760, NSWidth(screen) - 32), MIN(460, NSHeight(screen) - 100));
    NSWindow *window;
    FinderView *view;

    // centred a little right and up like the demo, each new window stepped down from the last
    frame.origin.x = floor(NSMidX(screen) - NSWidth(frame) / 2 + 60 + 24 * [_windows count]);
    frame.origin.y = floor(NSMidY(screen) - NSHeight(frame) / 2 + 30 - 24 * [_windows count]);
    window = [[NSWindow alloc] initWithContentRect:frame
                                         styleMask:NSTitledWindowMask | NSClosableWindowMask |
                                                   NSMiniaturizableWindowMask | NSResizableWindowMask |
                                                   NSFullSizeContentViewWindowMask
                                           backing:NSBackingStoreBuffered
                                             defer:NO];
    // one unified bar like the demo, the sidebar and toolbar drawn where the title bar was
    [window setTitlebarAppearsTransparent:YES];
    [window setTitleVisibility:NSWindowTitleHidden];
    [window setToolbarStyle:NSWindowToolbarStyleUnified];
    [window setMinSize:NSMakeSize(420, 260)];
    [window setDelegate:self];
    [window setReleasedWhenClosed:NO];
    view = [[FinderView alloc] initWithFrame:[[window contentView] bounds] path:path delegate:self];
    [window setContentView:view];
    [window setTitle:[path isEqualToString:@"/"] ? @"PureDarwin" : [path isEqualToString:FinderTrashPath()] ? NSLocalizedString(@"Trash", @"") : [path lastPathComponent]];
    [window makeFirstResponder:view];
    [view release];
    [_windows addObject:window];
    [window release];
    [window makeKeyAndOrderFront:nil];
}

- (void)finderView:(FinderView *)view openFolder:(NSString *)path
{
    [self openWindowAtPath:path];
}

// the desktop sits at the desktop icon level over the whole screen, retried until the screen has a size
- (void)placeDesktop:(id)sender
{
    NSRect screen = [[NSScreen mainScreen] frame];

    if (NSWidth(screen) < 100) {
        [self performSelector:@selector(placeDesktop:) withObject:nil afterDelay:0.25];
        return;
    }
    if (_desktop == nil) {
        FinderDesktopView *view;

        _desktop = [[NSClassFromString(@"FinderDesktopWindow") alloc] initWithContentRect:screen styleMask:NSBorderlessWindowMask
                                                                                    backing:NSBackingStoreBuffered defer:NO];
        [_desktop setLevel:CGWindowLevelForKey(kCGDesktopIconWindowLevelKey)];
        [_desktop setReleasedWhenClosed:NO];
        [_desktop setHasShadow:NO];
        view = [[FinderDesktopView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(screen), NSHeight(screen)) delegate:self];
        [_desktop setContentView:view];
        [view release];
    }
    [_desktop setFrame:screen display:YES];
    [_desktop orderFront:nil];
}

// ---- Finder Settings: the preference each control writes rides along in its alternate title ----

// key, then its choices as value and title, the first is the default
- (NSArray *)settingChoices
{
    NSArray *sizes = @[ @[ @64, NSLocalizedString(@"Medium", @"") ], @[ @48, NSLocalizedString(@"Small", @"") ],
                        @[ @96, NSLocalizedString(@"Large", @"") ], @[ @128, NSLocalizedString(@"Extra Large", @"") ] ];

    return @[
        @[ @"NewWindowTarget", NSLocalizedString(@"New windows show:", @""),
           @[ @[ @"Home", NSLocalizedString(@"Home", @"") ], @[ @"Desktop", NSLocalizedString(@"Desktop", @"") ],
              @[ @"Documents", NSLocalizedString(@"Documents", @"") ], @[ @"Downloads", NSLocalizedString(@"Downloads", @"") ],
              @[ @"Applications", NSLocalizedString(@"Applications", @"") ], @[ @"Computer", NSLocalizedString(@"Computer", @"") ] ] ],
        @[ @"IconSize", NSLocalizedString(@"Icon size in windows:", @""), sizes ],
        @[ @"DesktopIconSize", NSLocalizedString(@"Icon size on the desktop:", @""), sizes ],
    ];
}

- (NSArray *)settingNamed:(NSString *)key
{
    for (NSArray *setting in [self settingChoices]) {
        if ([setting[0] isEqualToString:key])
            return setting;
    }
    return nil;
}

- (void)refreshSettings
{
    for (NSButton *control in [[_settings contentView] subviews]) {
        NSString *key = [control isKindOfClass:[NSButton class]] ? [control alternateTitle] : nil;
        NSArray *setting = [self settingNamed:key];
        id value;

        if (key == nil)
            continue;
        if (setting == nil) {
            [control setState:FinderOption(key) ? NSOnState : NSOffState];
            continue;
        }
        value = FinderPref(key);
        [control setTitle:setting[2][0][1]];
        for (NSArray *choice in setting[2]) {
            if ([choice[0] isEqual:value])
                [control setTitle:choice[1]];
        }
    }
}

- (void)toggleSetting:(NSButton *)sender
{
    FinderSetPref([sender alternateTitle], @([sender state] == NSOnState));
    FinderReloadAll();
}

- (void)chooseSetting:(NSButton *)sender
{
    NSArray *setting = [self settingNamed:[sender alternateTitle]];
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];

    for (NSArray *choice in setting[2]) {
        NSMenuItem *item = addItem(menu, choice[1], @selector(choseSetting:), @"", 0);

        [item setTarget:self];
        [item setRepresentedObject:@[ setting[0], choice[0] ]];
        [item setState:[[sender title] isEqualToString:choice[1]] ? NSOnState : NSOffState];
    }
    [NSMenu popUpContextMenu:menu withEvent:[NSApp currentEvent] forView:sender];
}

- (void)choseSetting:(NSMenuItem *)item
{
    FinderSetPref([item representedObject][0], [item representedObject][1]);
    FinderReloadAll();
    [self refreshSettings];
}

- (void)buildSettings
{
    // a heading, then its switches
    NSArray *groups = @[
        @[ NSLocalizedString(@"Show these items on the desktop:", @""),
           @[ @"ShowDesktopItems", NSLocalizedString(@"Files and folders", @"") ],
           @[ @"ShowHardDrivesOnDesktop", NSLocalizedString(@"Hard disks", @"") ],
           @[ @"ShowExternalHardDrivesOnDesktop", NSLocalizedString(@"External disks", @"") ],
           @[ @"ShowRemovableMediaOnDesktop", NSLocalizedString(@"Removable media", @"") ],
           @[ @"ShowMountedServersOnDesktop", NSLocalizedString(@"Connected servers", @"") ] ],
        @[ NSLocalizedString(@"In windows:", @""),
           @[ @"FoldersFirst", NSLocalizedString(@"Keep folders on top", @"") ],
           @[ @"ShowExtensions", NSLocalizedString(@"Show filename extensions", @"") ],
           @[ @"ShowHiddenFiles", NSLocalizedString(@"Show hidden files", @"") ],
           @[ @"ShowPathBar", NSLocalizedString(@"Show path bar", @"") ],
           @[ @"ShowStatusBar", NSLocalizedString(@"Show status bar", @"") ] ],
        @[ NSLocalizedString(@"Trash:", @""),
           @[ @"WarnOnEmptyTrash", NSLocalizedString(@"Ask before emptying the Trash", @"") ] ],
    ];
    const CGFloat W = 400, H = 520;
    NSRect screen = [[NSScreen mainScreen] visibleFrame];
    NSView *content;
    CGFloat y = H - 40;

    _settings = [[NSPanel alloc] initWithContentRect:NSMakeRect(floor(NSMidX(screen) - W / 2), floor(NSMidY(screen) - H / 2), W, H)
                                           styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask
                                             backing:NSBackingStoreBuffered defer:NO];
    [_settings setTitle:NSLocalizedString(@"Finder Settings", @"")];
    [_settings setReleasedWhenClosed:NO];
    content = [_settings contentView];
    for (NSArray *setting in [self settingChoices]) {
        NSButton *button = [[[NSButton alloc] initWithFrame:NSMakeRect(214, y - 4, 160, 26)] autorelease];

        [content addSubview:FinderLabel(setting[1], [NSFont systemFontOfSize:13], NSMakeRect(24, y, 186, 20))];
        [button setBezelStyle:NSRoundedBezelStyle];
        [button setAlternateTitle:setting[0]];
        [button setTarget:self];
        [button setAction:@selector(chooseSetting:)];
        [content addSubview:button];
        y -= 32;
    }
    y -= 6;
    for (NSArray *group in groups) {
        [content addSubview:FinderLabel(group[0], [NSFont boldSystemFontOfSize:13], NSMakeRect(24, y, W - 48, 20))];
        y -= 26;
        for (NSArray *row in [group subarrayWithRange:NSMakeRange(1, [group count] - 1)]) {
            NSButton *box = [[[NSButton alloc] initWithFrame:NSMakeRect(40, y, W - 64, 22)] autorelease];

            [box setButtonType:NSSwitchButton];
            [box setTitle:row[1]];
            [box setAlternateTitle:row[0]];
            [box setTarget:self];
            [box setAction:@selector(toggleSetting:)];
            [content addSubview:box];
            y -= 26;
        }
        y -= 6;
    }
}

- (IBAction)showSettings:(id)sender
{
    if (_settings == nil)
        [self buildSettings];
    [self refreshSettings];
    [NSApp activateIgnoringOtherApps:YES];
    [_settings makeKeyAndOrderFront:nil];
}

- (IBAction)newWindow:(id)sender
{
    NSString *target = FinderPref(@"NewWindowTarget"), *path = NSHomeDirectory();
    BOOL dir = NO;

    if ([target isEqual:@"Computer"])
        path = @"/";
    else if ([target isEqual:@"Applications"])
        path = @"/Applications";
    else if ([target isKindOfClass:[NSString class]] && ![target isEqualToString:@"Home"])
        path = [path stringByAppendingPathComponent:target];
    if (![[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&dir] || !dir)
        path = NSHomeDirectory();
    [self openWindowAtPath:path];
}

- (void)finderView:(FinderView *)view didChangePath:(NSString *)path
{
    [[view window] setTitle:[path isEqualToString:@"/"] ? @"PureDarwin" : [path isEqualToString:FinderTrashPath()] ? NSLocalizedString(@"Trash", @"") : [path lastPathComponent]];
}

- (void)finderView:(FinderView *)view openApplication:(NSString *)path
{
    if ([[path lastPathComponent] isEqualToString:@"Finder.app"])
        [self newWindow:nil];
    else
        [[NSWorkspace sharedWorkspace] launchApplication:path];
}

- (void)windowWillClose:(NSNotification *)note
{
    [[[note object] retain] autorelease];
    [_windows removeObject:[note object]];
}

// Finder stays running with no windows, as on macOS, the Dock or a launch brings a window back
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible
{
    BOOL shown = NO;

    // the desktop is always up, so only a browser window counts
    for (NSWindow *w in _windows)
        shown = shown || [w isVisible];
    if (!shown)
        [self newWindow:nil];
    return YES;
}

- (IBAction)emptyTrash:(id)sender
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *trash = FinderTrashPath();
    NSMutableArray *items = [NSMutableArray array];
    NSAlert *alert;
    NSEvent *event = [NSApp currentEvent];

    // PD's menus ignore shift, so a plain command-delete can land here and belongs to Move to Trash
    if ([event type] == NSKeyDown && ([event modifierFlags] & NSShiftKeyMask) == 0) {
        [NSApp sendAction:@selector(moveToTrash:) to:nil from:sender];
        return;
    }
    for (NSString *name in [fm contentsOfDirectoryAtPath:trash error:NULL]) {
        if (![name isEqualToString:@".PutBack.plist"])
            [items addObject:[trash stringByAppendingPathComponent:name]];
    }
    if ([items count] == 0)
        return;
    void (^empty)(NSInteger) = ^(NSInteger code) {
        if (code != NSAlertFirstButtonReturn)
            return;
        [FinderJob remove:items window:[_windows lastObject] done:^(NSArray *gone, NSString *failed, NSError *error) {
            if ([gone count] == [items count])
                [fm removeItemAtPath:[trash stringByAppendingPathComponent:@".PutBack.plist"] error:NULL];
            FinderReloadAll();
            if (failed != nil)
                FinderShowError([_windows lastObject], [NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be deleted.", @""),
                                                        [failed lastPathComponent]], error);
        }];
    };
    if (!FinderOption(@"WarnOnEmptyTrash")) {
        empty(NSAlertFirstButtonReturn);
        return;
    }
    alert = [[[NSAlert alloc] init] autorelease];
    [alert setAlertStyle:NSWarningAlertStyle];
    [alert setMessageText:NSLocalizedString(@"Are you sure you want to permanently erase the items in the Trash?", @"")];
    [alert setInformativeText:NSLocalizedString(@"You can’t undo this action.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Empty Trash", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    FinderRunSheet(alert, [_windows lastObject], empty);
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    if ([item action] == @selector(emptyTrash:))
        return [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:FinderTrashPath() error:NULL] count] > 0;
    return YES;
}

// a folder to open, with an item in it to select
- (void)openRequested:(NSNotification *)note
{
    NSString *path = [[note userInfo] objectForKey:@"path"], *select = [[note userInfo] objectForKey:@"select"];
    BOOL dir = NO;

    if (![path isKindOfClass:[NSString class]] || ![[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&dir] || !dir)
        return;
    [NSApp activateIgnoringOtherApps:YES];
    [self openWindowAtPath:path];
    if ([select isKindOfClass:[NSString class]])
        [(FinderView *)[[_windows lastObject] contentView] reloadSelecting:@[ select ]];
}

// what another app opens or reveals with Finder while it runs, at launch the arguments name it
- (BOOL)application:(NSApplication *)app openFile:(NSString *)path
{
    BOOL dir = NO;

    if (_windows == nil || ![[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&dir])
        return NO;
    // an app is a file to whoever looks at it
    dir = dir && ![[path pathExtension] isEqualToString:@"app"];
    [self openWindowAtPath:dir ? path : [path stringByDeletingLastPathComponent]];
    if (!dir)
        [(FinderView *)[[_windows lastObject] contentView] reloadSelecting:@[ path ]];
    return YES;
}

- (void)reloadRequested:(NSNotification *)note
{
    FinderReloadAll();
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    _windows = [[NSMutableArray alloc] init];
    [self buildMenu];
    [self makeHomeFolders];
    // the Dock opens folders and reveals apps in the running Finder, and says when it emptied the trash
    [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(openRequested:)
                                                            name:@"org.puredarwin.Finder.open" object:nil];
    [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(reloadRequested:)
                                                            name:@"org.puredarwin.Finder.reload" object:nil];
    // the desktop unless CreateDesktop is off, as on macOS
    id create = FinderPref(@"CreateDesktop");
    if (create == nil || [create boolValue]) {
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(placeDesktop:)
                                                     name:NSApplicationDidChangeScreenParametersNotification object:nil];
        [self placeDesktop:nil];
    }
    // a folder passed by open or LaunchServices gets the first window, a file its folder
    NSArray *args = [[NSProcessInfo processInfo] arguments];
    BOOL opened = NO;
    for (NSUInteger i = 1; i < [args count]; i++) {
        NSString *path = [args objectAtIndex:i];
        BOOL dir = NO;

        if ([path hasPrefix:@"-"] || ![[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&dir])
            continue;
        [self openWindowAtPath:dir ? path : [path stringByDeletingLastPathComponent]];
        opened = YES;
    }
    // the session starts Finder with -desktop, for the desktop alone
    if (!opened && ![args containsObject:@"-desktop"])
        [self newWindow:nil];
}

@end

int main(int argc, const char *argv[])
{
    // Finder's windows go to the compositor through shared memory for now. On amdgpu the dma-buf path showed a half-drawn frame
    // under a desktop drag selection, the desktop colour where the picture belongs, while the cursor moved. Remove once that is fixed
    setenv("PD_O2_NO_DMABUF", "1", 0);
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    for (int sig = SIGILL; sig <= SIGSYS; sig++) {
        if (sig == SIGKILL)
            continue;
        if (sig == SIGILL || sig == SIGTRAP || sig == SIGABRT || sig == SIGFPE || sig == SIGBUS || sig == SIGSEGV || sig == SIGSYS)
            signal(sig, crashed);
    }
    NSApplication *app = [NSApplication sharedApplication];
    FinderController *controller = [[FinderController alloc] init];

    [app setDelegate:controller];
    [app run];

    [controller release];
    [pool release];
    return 0;
}
