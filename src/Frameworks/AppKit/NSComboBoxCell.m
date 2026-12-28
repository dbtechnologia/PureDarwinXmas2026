/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSComboBoxCell.h>
#import <AppKit/NSComboBox.h>
#import <AppKit/PDControlDrawing.h>
#import <AppKit/NSButtonCell.h>
#import <AppKit/NSComboBoxWindow.h>
#import <Foundation/NSKeyedArchiver.h>
#import <AppKit/NSGraphicsStyle.h>
#import <AppKit/NSRaise.h>
#import <objc/runtime.h>

// how a combo box and its cell ask for rows, both forms take the sender first
@interface NSObject (PDComboBoxDataSource)
-(NSInteger)numberOfItemsInComboBox:(NSComboBox *)comboBox;
-comboBox:(NSComboBox *)comboBox objectValueForItemAtIndex:(NSInteger)index;
-(NSString *)comboBox:(NSComboBox *)comboBox completedString:(NSString *)string;
-(NSInteger)numberOfItemsInComboBoxCell:(NSComboBoxCell *)cell;
-comboBoxCell:(NSComboBoxCell *)cell objectValueForItemAtIndex:(NSInteger)index;
@end

@implementation NSComboBoxCell

static char buttonCellKey;

// the cell that draws the arrow part, Qt's mac style reads it through key value coding
-(NSButtonCell *)_buttonCell {
   NSButtonCell *cell=objc_getAssociatedObject(self,&buttonCellKey);

   if(cell==nil){
      cell=[[[NSButtonCell alloc] initTextCell:@""] autorelease];
      [cell setBordered:_isButtonBordered];
      [cell setEnabled:_buttonEnabled];
      objc_setAssociatedObject(self,&buttonCellKey,cell,OBJC_ASSOCIATION_RETAIN);
   }
   return cell;
}

-(void)encodeWithCoder:(NSCoder *)coder {
   NSUnimplementedMethod();
}

// a combo box made in code has the bordered button and an empty list, as one from a nib does
-initTextCell:(NSString *)string {
   [super initTextCell:string];
   if(_objectValues==nil)
    _objectValues=[[NSMutableArray alloc] init];
   _numberOfVisibleItems=5;
   _hasVerticalScroller=YES;
   _isButtonBordered=YES;
   _buttonEnabled=([_objectValues count]>0)?YES:NO;
   _buttonPressed=NO;
   [self setEditable:YES];
   [self setBezeled:YES];
   return self;
}

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];

   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;
    
    _dataSource=[keyed decodeObjectForKey:@"NSDataSource"];
    _objectValues=[[NSMutableArray alloc] initWithArray:[keyed decodeObjectForKey:@"NSPopUpListData"]];
    _numberOfVisibleItems=[keyed decodeIntForKey:@"NSVisibleItemCount"];
    _usesDataSource=[keyed decodeBoolForKey:@"NSUsesDataSource"];
    _hasVerticalScroller=[keyed decodeBoolForKey:@"NSHasVerticalScroller"];
    _completes=[keyed decodeBoolForKey:@"NSCompletes"];
    _isButtonBordered=YES;
    _buttonEnabled=YES;
    _buttonPressed=NO;
   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"-[%@ %s] is not implemented for coder %@",[self class], sel_getName(_cmd),coder];
   }

   return self;
}

-(void)dealloc {
   [_objectValues release];
   [super dealloc];
}

-copyWithZone:(NSZone *)zone {
    NSComboBoxCell *copy = [super copyWithZone:zone];

    copy->_objectValues=[_objectValues mutableCopy];

    return copy;
}

-dataSource {
   return _dataSource;
}

// the rows as the list shows them, from the data source or from the values kept here
-(NSArray *)_pdRows {
   NSMutableArray *result;
   NSComboBox     *box=[_controlView isKindOfClass:[NSComboBox class]]?(NSComboBox *)_controlView:nil;
   NSInteger       i,count;
   BOOL            asksBox;

   if(!_usesDataSource)
    return _objectValues;
   asksBox=(box!=nil && [_dataSource respondsToSelector:@selector(numberOfItemsInComboBox:)] && [_dataSource respondsToSelector:@selector(comboBox:objectValueForItemAtIndex:)]);
   if(!asksBox && (![_dataSource respondsToSelector:@selector(numberOfItemsInComboBoxCell:)] || ![_dataSource respondsToSelector:@selector(comboBoxCell:objectValueForItemAtIndex:)]))
    return [NSArray array];
   count=asksBox?[_dataSource numberOfItemsInComboBox:box]:[_dataSource numberOfItemsInComboBoxCell:self];
   result=[NSMutableArray array];
   for(i=0;i<count;i++){
    id value=asksBox?[_dataSource comboBox:box objectValueForItemAtIndex:i]:[_dataSource comboBoxCell:self objectValueForItemAtIndex:i];

    [result addObject:value!=nil?value:@""];
   }
   return result;
}

// the notification, and the message a combo box delegate gets for it
-(void)_pdPost:(NSString *)name to:(SEL)selector {
   NSNotification *note;
   id              delegate;

   if(![_controlView isKindOfClass:[NSComboBox class]])
    return;
   note=[NSNotification notificationWithName:name object:_controlView];
   [[NSNotificationCenter defaultCenter] postNotification:note];
   delegate=[(NSComboBox *)_controlView delegate];
   if([delegate respondsToSelector:selector])
    [delegate performSelector:selector withObject:note];
}

-(BOOL)usesDataSource {
   return _usesDataSource;
}

-(BOOL)isButtonBordered {
   return _isButtonBordered;
}

-(CGFloat)itemHeight {
   return _itemHeight;
}

-(BOOL)hasVerticalScroller {
   return _hasVerticalScroller;
}

-(NSSize)intercellSpacing {
   return _intercellSpacing;
}

-(BOOL)completes {
   return _completes;
}

-(NSInteger)numberOfVisibleItems {
   return _numberOfVisibleItems;
}

-(void)setDataSource:value {
   _dataSource=value;
   [self noteNumberOfItemsChanged];
}

-(void)setUsesDataSource:(BOOL)value {
   _usesDataSource=value;
   [self noteNumberOfItemsChanged];
}

-(void)setButtonBordered:(BOOL)value {
   _isButtonBordered=value;
}

-(void)setItemHeight:(CGFloat)value {
   _itemHeight=value;
}

-(void)setHasVerticalScroller:(BOOL)value {
   _hasVerticalScroller=value;
}

-(void)setIntercellSpacing:(NSSize)value {
   _intercellSpacing=value;
}

-(void)setCompletes:(BOOL)flag {
   _completes=flag;
}

-(void)setNumberOfVisibleItems:(NSInteger)value {
   _numberOfVisibleItems=value;
}

-(NSInteger)numberOfItems {
   return [[self _pdRows] count];
}

-(NSArray *)objectValues {
   return _objectValues;
}

-itemObjectValueAtIndex:(NSInteger)index {
   return [_objectValues objectAtIndex:index];
}

-(NSInteger)indexOfItemWithObjectValue:(id)object {
   return [_objectValues indexOfObject:object];
}

-(void)addItemWithObjectValue:(id)object {
   [_objectValues addObject:object];
   _buttonEnabled=([_objectValues count]>0)?YES:NO;
}

-(void)addItemsWithObjectValues:(NSArray *)objects {
   [_objectValues addObjectsFromArray:objects];
   _buttonEnabled=([_objectValues count]>0)?YES:NO;
}

-(void)removeAllItems {
   [_objectValues removeAllObjects];
   _buttonEnabled=([_objectValues count]>0)?YES:NO;
}

-(void)removeItemAtIndex:(NSInteger)index {
   [_objectValues removeObjectAtIndex:index];
   _buttonEnabled=([_objectValues count]>0)?YES:NO;
}

-(void)removeItemWithObjectValue:value {
   [_objectValues removeObject:value];
   _buttonEnabled=([_objectValues count]>0)?YES:NO;
}

-(void)insertItemWithObjectValue:(id)object atIndex:(NSInteger)index {
   [_objectValues insertObject:object atIndex:index];
   _buttonEnabled=([_objectValues count]>0)?YES:NO;
}

-(NSInteger)indexOfSelectedItem {
   NSUInteger index = [self objectValue]!=nil?[[self _pdRows] indexOfObject:[self objectValue]]:NSNotFound;

   return (index != NSNotFound)?index:-1;
}

-objectValueOfSelectedItem {
   if (!_usesDataSource)
     return [self objectValue];
   else
   {
     NSLog(@"*** -[%@ %s] should not be called when usesDataSource is set to YES",[self class], sel_getName(_cmd));
     return NULL;
   }
}

-(void)selectItemAtIndex:(NSInteger)index {
    NSArray *rows=[self _pdRows];

    if (index < 0 || index >= (NSInteger)[rows count] || index == [self indexOfSelectedItem])
        return;

    [self setObjectValue:[rows objectAtIndex:index]];
    [self _pdPost:NSComboBoxSelectionDidChangeNotification to:@selector(comboBoxSelectionDidChange:)];
}

-(void)selectItemWithObjectValue:value {
   if (!_usesDataSource)
   {
      NSInteger index = [_objectValues indexOfObject:value];
      [self selectItemAtIndex:(index != NSNotFound)?index:-1];
   }
   else
      NSLog(@"*** -[%@ %s] should not be called when usesDataSource is set to YES",[self class], sel_getName(_cmd));
}

-(void)deselectItemAtIndex:(NSInteger)index {
   if(index<0 || index!=[self indexOfSelectedItem])
    return;

   [self setObjectValue:nil];
   [self _pdPost:NSComboBoxSelectionDidChangeNotification to:@selector(comboBoxSelectionDidChange:)];
}

// the list is as tall as its rows and only exists while it is open, so there is nothing to scroll
-(void)scrollItemAtIndexToTop:(NSInteger)index {
}

-(void)scrollItemAtIndexToVisible:(NSInteger)index {
}

-(void)noteNumberOfItemsChanged {
   _buttonEnabled=([self numberOfItems]>0)?YES:NO;
   [_controlView setNeedsDisplay:YES];
}

-(void)reloadData {
   [self noteNumberOfItemsChanged];
}

- (NSString *)completedString:(NSString *)string {
    NSArray  *rows;
    NSInteger i, count;

    if (_usesDataSource == YES) {
        if ([_dataSource respondsToSelector:@selector(comboBoxCell:completedString:)] == YES)
            return [_dataSource comboBoxCell:self completedString:string];
        if ([_controlView isKindOfClass:[NSComboBox class]] && [_dataSource respondsToSelector:@selector(comboBox:completedString:)])
            return [_dataSource comboBox:(NSComboBox *)_controlView completedString:string];
    }

    rows = [self _pdRows];
    count = [rows count];

    for (i = 0; i < count; ++i) {
        NSString *stringValue;

        if ([[rows objectAtIndex:i] isKindOfClass:[NSString class]])
            stringValue = [rows objectAtIndex:i];
        else
            stringValue = [[rows objectAtIndex:i] description];
        
        if ([stringValue hasPrefix:string])
            return stringValue;
    }

    return nil;
}

-(NSSize)cellSize {
   NSSize size=[_controlView frame].size;
   size.width  -= 3.0;
   size.height -= 2.0;
   return size;
}

-(NSRect)buttonRectForBounds:(NSRect)rect {
   rect.origin.x=(rect.origin.x+rect.size.width)-rect.size.height;
   rect.size.width=rect.size.height;
   return rect;
}

-(BOOL)trackMouse:(NSEvent *)event inRect:(NSRect)cellFrame ofView:(NSView *)controlView untilMouseUp:(BOOL)flag {
   NSComboBoxWindow *window;
   NSPoint           origin=[controlView bounds].origin;
   NSSize            size=[self cellSize];
   NSPoint           check=[controlView convertPoint:[event locationInWindow] fromView:nil];
   NSArray          *rows;
   NSUInteger        selectedIndex, previousIndex;

   _controlView=controlView;
   rows=[self _pdRows];
   if([rows count]==0)
    return NO;
   selectedIndex=previousIndex=[self objectValue]!=nil?[rows indexOfObject:[self objectValue]]:NSNotFound;

   if(!NSMouseInRect(check,[self buttonRectForBounds:cellFrame],[controlView isFlipped]))
    return NO;

   origin.y+=size.height;
   origin=[controlView convertPoint:origin toView:nil];
   origin=[[controlView window] convertBaseToScreen:origin];
   size.width+=1.0;

   window=[[NSComboBoxWindow alloc] initWithFrame:(NSRect){origin,size}];

   [window setObjectArray:rows];
   [window setSelectedIndex:selectedIndex];
   if([self font] != nil)
      [window setFont:[self font]];

   [self _pdPost:NSComboBoxWillPopUpNotification to:@selector(comboBoxWillPopUp:)];
   _buttonPressed=YES;
   [window makeKeyAndOrderFront:self];
   selectedIndex = [window runTrackingWithEvent:event];
   [self _pdPost:NSComboBoxWillDismissNotification to:@selector(comboBoxWillDismiss:)];
   [window close]; // release when closed=YES
   _buttonPressed=NO;

   if (selectedIndex != NSNotFound && selectedIndex < [rows count])
   {
      if (selectedIndex != previousIndex)
         [self _pdPost:NSComboBoxSelectionIsChangingNotification to:@selector(comboBoxSelectionIsChanging:)];
      NSTextView *editor = [controlView currentEditor];
      NSObject   *object = [rows objectAtIndex:selectedIndex];
      if (editor && object)
      {
         NSString           *string = nil;
         NSAttributedString *attstr = nil;

         if (_formatter)
            string = [_formatter stringForObjectValue:object];

         if (!string)
            if ([object isKindOfClass:[NSString class]])
               string = object;
            else if ([object isKindOfClass:[NSAttributedString class]])
               if ([editor isRichText])
                  attstr = object;
               else
                  string = [object string];
            else if ([object respondsToSelector:@selector(descriptionWithLocale:)])
               string = [object descriptionWithLocale:[NSLocale currentLocale]];
            else if ([object respondsToSelector:@selector(description)])
               string = [object description];
            else
               string = @"";

         if (attstr)
            [[(NSTextView *)editor textStorage] setAttributedString:attstr];
         else
            [editor setString:string];

         [editor setSelectedRange:NSMakeRange(0, [[editor string] length])];
         [self endEditing:editor];
      }
      else
         [self setObjectValue:object];
      if (selectedIndex != previousIndex)
         [self _pdPost:NSComboBoxSelectionDidChangeNotification to:@selector(comboBoxSelectionDidChange:)];
      if (editor == nil || _sendsActionOnEndEditing)
         [(NSControl *)controlView sendAction:[(NSControl *)controlView action] to:[(NSControl *)controlView target]];
   }

   return YES;
}

// the field is a rounded text field three points narrower than the frame, 22 rows tall
static NSRect comboFieldRect(NSRect frame,BOOL flipped) {
   frame.size.width-=3;
   return PDRectFromTop(frame,flipped,floor((frame.size.height-24)/2)+1,22);
}

-(NSRect)titleRectForBounds:(NSRect)rect {
   NSRect field=comboFieldRect(rect,PDLayoutFlipped([self controlView]));
   NSRect result=[super titleRectForBounds:field];

   result.origin.x=NSMinX(field)+7;
   result.size.width=NSMaxX(field)-21-4-result.origin.x;
   return result;
}

-(void)drawInteriorWithFrame:(NSRect)frame inView:(NSView *)controlView {
   [super drawInteriorWithFrame:frame inView:controlView];
}

-(void)drawWithFrame:(NSRect)frame inView:(NSView *)controlView {
   PDDrawContext c=PDCurrentDrawContext(controlView);
   NSRect field=comboFieldRect(frame,c.flipped);
   NSRect box=PDRectFromTop(NSMakeRect(NSMaxX(field)-18,0,16,field.size.height),c.flipped,3,16);
   NSColor *background=[self drawsBackground] ? [self backgroundColor] : nil;

   box.origin.y+=NSMinY(field);
   _controlView=controlView;
   PDDrawTextFieldBezel(c,field,background,4);
   [self drawInteriorWithFrame:frame inView:controlView];
   if(_isButtonBordered)
    PDDrawArrowBox(c,box,NO,_buttonEnabled && [self isEnabled]);
}

@end
