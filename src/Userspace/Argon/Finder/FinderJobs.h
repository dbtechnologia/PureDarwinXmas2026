// FinderJobs.h - copies, moves and removals in the background, with a window to follow and cancel them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>

// the paths a job finished, then the item it stopped at and why. A cancelled job stopped at none
typedef void (^FinderJobDone)(NSArray *finished, NSString *failed, NSError *error);

@interface FinderJob : NSObject

// each source to the destination at the same index, none of which may exist. A cancelled copy or move leaves
// everything as it was: what it had made is removed, and a move lets go of the originals only at the very end
+ (void)copy:(NSArray *)sources to:(NSArray *)dests move:(BOOL)move message:(NSString *)message window:(NSWindow *)window
        done:(FinderJobDone)done;
// for good, cancelling keeps what is still there
+ (void)remove:(NSArray *)paths window:(NSWindow *)window done:(FinderJobDone)done;

@end

// whether only an administrator may change this folder (/Applications), which a job then asks for
BOOL FinderNeedsHelper(NSString *folder);
unsigned long long FinderSizeOfPath(NSString *path);
NSString *FinderByteString(unsigned long long bytes);
