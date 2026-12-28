/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <AppKit/NSTextAttachmentCell.h>
#import <objc/runtime.h>
#import <Foundation/NSFileWrapper.h>
#import <AppKit/NSTextAttachment.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSWorkspace.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSRaise.h>

static char pictureKey;

@implementation NSTextAttachmentCell

// the cell's own image, or the picture in the attached file, or the icon of a file that is no picture
-(NSImage *)_pdPicture {
   NSImage       *result=[self image];
   NSFileWrapper *wrapper=[_attachment fileWrapper];

   if(result!=nil || wrapper==nil)
    return result;
   result=objc_getAssociatedObject(self,&pictureKey);
   if(result==nil){
    if([wrapper isRegularFile])
     result=[[[NSImage alloc] initWithData:[wrapper regularFileContents]] autorelease];
    if(result==nil || [result size].width<=0 || [result size].height<=0){
     NSString *name=[wrapper preferredFilename]!=nil?[wrapper preferredFilename]:[wrapper filename];

     result=[[NSWorkspace sharedWorkspace] iconForFileType:[name pathExtension]!=nil?[name pathExtension]:@""];
    }
    objc_setAssociatedObject(self,&pictureKey,result,OBJC_ASSOCIATION_RETAIN);
   }
   return result;
}

-(NSTextAttachment *)attachment {
   return _attachment;
}

-(void)setAttachment:(NSTextAttachment *)attachment {
   _attachment=attachment;
   objc_setAssociatedObject(self,&pictureKey,nil,OBJC_ASSOCIATION_RETAIN);
}

-(NSSize)cellSize {
   NSImage *picture=[self _pdPicture];

   return picture!=nil?[picture size]:NSMakeSize(0,0);
}

-(NSPoint)cellBaselineOffset {
   return NSMakePoint(0,0);
}

-(NSRect)cellFrameForTextContainer:(NSTextContainer *)textContainer proposedLineFragment:(NSRect)proposedRect glyphPosition:(NSPoint)glyphPoint characterIndex:(NSUInteger)characterIndex {
   NSRect result;

   result.origin=[self cellBaselineOffset];
   result.size=[self cellSize];
   return result;
}

-(BOOL)wantsToTrackMouse {
   return YES;
}

-(BOOL)wantsToTrackMouseForEvent:(NSEvent *)event inRect:(NSRect)rect ofView:(NSView *)view atCharacterIndex:(NSUInteger)characterIndex {
   return [self wantsToTrackMouse];
}

-(BOOL)trackMouse:(NSEvent *)event inRect:(NSRect)rect ofView:(NSView *)view atCharacterIndex:(NSUInteger)characterIndex untilMouseUp:(BOOL)untilMouseUp {
   return [self trackMouse:event inRect:rect ofView:view untilMouseUp:untilMouseUp];
}

-(BOOL)trackMouse:(NSEvent *)event inRect:(NSRect)rect ofView:(NSView *)view untilMouseUp:(BOOL)untilMouseUp {
   return NO;
}

-(void)highlight:(BOOL)highlight withFrame:(NSRect)frame inView:(NSView *)view {
   [self drawWithFrame:frame inView:view];
   if(highlight){
    [[[NSColor selectedTextBackgroundColor] colorWithAlphaComponent:0.5] set];
    NSRectFillUsingOperation(frame,NSCompositeSourceOver);
   }
}

-(void)drawWithFrame:(NSRect)frame inView:(NSView *)view characterIndex:(NSUInteger)characterIndex layoutManager:(NSLayoutManager *)layoutManager {
   [self drawWithFrame:frame inView:view characterIndex:characterIndex];
}

-(void)drawWithFrame:(NSRect)frame inView:(NSView *)view characterIndex:(NSUInteger)characterIndex {
   [self drawWithFrame:frame inView:view];
}

-(void)drawWithFrame:(NSRect)frame inView:(NSView *)view {
   [[self _pdPicture] drawInRect:frame fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
}

@end
