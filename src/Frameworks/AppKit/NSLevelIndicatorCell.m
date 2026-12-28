/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSLevelIndicatorCell.h>
#import <AppKit/NSView.h>
#import <math.h>
#import <AppKit/NSGraphicsContext.h>
#import <Foundation/NSKeyedArchiver.h>
#import <AppKit/NSControl.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSRaise.h>

@implementation NSLevelIndicatorCell

-initWithLevelIndicatorStyle:(NSLevelIndicatorStyle)style {
   [super init];
   _style=style;
   _minValue=0;
   _maxValue=(_style==NSContinuousCapacityLevelIndicatorStyle)?100:5;
   _warningValue=_maxValue;
   _criticalValue=_maxValue;
   _numberOfTickMarks=0;
   _numberOfMajorTickMarks=0;
   _tickMarkPosition=NSTickMarkBelow;
   return self;
}

-init {
   return [self initWithLevelIndicatorStyle:NSContinuousCapacityLevelIndicatorStyle];
}

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];
   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;

    _style=[keyed decodeIntegerForKey:@"NSIndicatorStyle"];
    _minValue=[keyed decodeDoubleForKey:@"NSMinValue"];
    _maxValue=[keyed decodeDoubleForKey:@"NSMaxValue"];
    _warningValue=[keyed decodeDoubleForKey:@"NSWarningValue"];
    _criticalValue=[keyed decodeDoubleForKey:@"NSCriticalValue"];
    _numberOfTickMarks=[keyed decodeIntegerForKey:@"NSNumberOfTickMarks"];
    _numberOfMajorTickMarks=[keyed decodeIntegerForKey:@"NSNumberOfMajorTickMarks"];
    _tickMarkPosition=[keyed decodeIntegerForKey:@"NSTickMarkPosition"];
   }
   return self;
}

-(NSLevelIndicatorStyle)levelIndicatorStyle {
   return _style;
}

-(double)minValue {
   return _minValue;
}

-(double)maxValue {
   return _maxValue;
}

-(double)warningValue {
   return _warningValue;
}

-(double)criticalValue {
   return _criticalValue;
}

-(NSInteger)numberOfTickMarks {
   return _numberOfTickMarks;
}

-(NSInteger)numberOfMajorTickMarks {
   return _numberOfMajorTickMarks;
}

-(NSTickMarkPosition)tickMarkPosition {
   return _tickMarkPosition;
}

-(void)setLevelIndicatorStyle:(NSLevelIndicatorStyle)style {
   _style=style;
}

-(void)setMinValue:(double)value {
   _minValue=value;
}

-(void)setMaxValue:(double)value {
   _maxValue=value;
}

-(void)setWarningValue:(double)value {
   _warningValue=value;
}

-(void)setCriticalValue:(double)value {
   _criticalValue=value;
}

-(void)setNumberOfTickMarks:(NSInteger)count {
   _numberOfTickMarks=count;
}

-(void)setNumberOfMajorTickMarks:(NSInteger)count {
   _numberOfMajorTickMarks=count;
}

-(void)setTickMarkPosition:(NSTickMarkPosition)position {
   _tickMarkPosition=position;
}

-(void)setImage:(NSImage *)image {
}

#define TICKHEIGHT 5

-(NSRect)_pdTickMark:(NSInteger)index inFrame:(NSRect)frame {
   BOOL    top=(_tickMarkPosition==NSTickMarkAbove)==[[self controlView] isFlipped];
   CGFloat x;

   if(index<0 || index>=_numberOfTickMarks)
    return NSZeroRect;
   x=_numberOfTickMarks<2?NSMidX(frame):NSMinX(frame)+floor((NSWidth(frame)-1)*index/(_numberOfTickMarks-1));
   return NSMakeRect(x,top?NSMinY(frame):NSMaxY(frame)-TICKHEIGHT,1,TICKHEIGHT);
}

static NSBezierPath *starInRect(NSRect rect) {
   NSBezierPath *path=[NSBezierPath bezierPath];
   CGFloat       radius=MIN(NSWidth(rect),NSHeight(rect))/2;
   int           i;

   for(i=0;i<10;i++){
    CGFloat angle=M_PI/2+i*M_PI/5,length=(i&1)?radius*0.4:radius;
    NSPoint point=NSMakePoint(NSMidX(rect)+cos(angle)*length,NSMidY(rect)+sin(angle)*length);

    if(i==0)
     [path moveToPoint:point];
    else
     [path lineToPoint:point];
   }
   [path closePath];
   return path;
}

-(void)drawInteriorWithFrame:(NSRect)frame inView:(NSView *)view {
   double    value=[self doubleValue],range=_maxValue-_minValue;
   double    fraction=range>0?(value-_minValue)/range:0;
   NSRect    bar=frame;
   NSColor  *color=[NSColor colorWithCalibratedRed:0.2 green:0.75 blue:0.3 alpha:1];
   NSInteger i,cells=range>0?(NSInteger)ceil(range):0;

   fraction=MAX(0.0,MIN(1.0,fraction));
   if(_numberOfTickMarks>0){
    bar.size.height-=TICKHEIGHT+1;
    if((_tickMarkPosition==NSTickMarkAbove)==[view isFlipped])
     bar.origin.y+=TICKHEIGHT+1;
    [[NSColor controlTextColor] setFill];
    for(i=0;i<_numberOfTickMarks;i++)
     NSRectFill([self _pdTickMark:i inFrame:frame]);
   }

   // a critical value under the warning value means that low is bad
   if(_criticalValue>=_warningValue){
    if(_criticalValue<_maxValue && value>=_criticalValue)
     color=[NSColor redColor];
    else if(_warningValue<_maxValue && value>=_warningValue)
     color=[NSColor orangeColor];
   }
   else if(value<=_criticalValue)
    color=[NSColor redColor];
   else if(value<=_warningValue)
    color=[NSColor orangeColor];

   switch(_style){

    case NSContinuousCapacityLevelIndicatorStyle:
     [[NSColor colorWithCalibratedWhite:0.5 alpha:0.25] setFill];
     [[NSBezierPath bezierPathWithRoundedRect:bar xRadius:2 yRadius:2] fill];
     bar.size.width=floor(bar.size.width*fraction);
     if(bar.size.width>0){
      [color setFill];
      [[NSBezierPath bezierPathWithRoundedRect:bar xRadius:2 yRadius:2] fill];
     }
     break;

    case NSDiscreteCapacityLevelIndicatorStyle:
     for(i=0;i<cells;i++){
      CGFloat left=floor(NSWidth(bar)*i/cells),right=floor(NSWidth(bar)*(i+1)/cells);
      NSRect  cell=NSMakeRect(NSMinX(bar)+left,NSMinY(bar),MAX(right-left-1,1),NSHeight(bar));

      [(i<value-_minValue)?color:[NSColor colorWithCalibratedWhite:0.5 alpha:0.25] setFill];
      [[NSBezierPath bezierPathWithRoundedRect:cell xRadius:1.5 yRadius:1.5] fill];
     }
     break;

    case NSRelevancyLevelIndicatorStyle:
     [[NSColor controlTextColor] setFill];
     for(i=0;i<floor(NSWidth(bar)*fraction);i+=2)
      NSRectFillUsingOperation(NSMakeRect(NSMinX(bar)+i,NSMinY(bar),1,NSHeight(bar)),NSCompositeSourceOver);
     break;

    case NSRatingLevelIndicatorStyle:{
     CGFloat side=MIN(NSHeight(bar),14);

     for(i=0;i<cells && (i+1)*side<=NSWidth(bar);i++){
      NSRect cell=NSMakeRect(NSMinX(bar)+i*side,floor(NSMidY(bar)-side/2),side,side);

      if([view isFlipped]){
       [NSGraphicsContext saveGraphicsState];
       CGContextTranslateCTM([[NSGraphicsContext currentContext] graphicsPort],0,NSMinY(cell)+NSMaxY(cell));
       CGContextScaleCTM([[NSGraphicsContext currentContext] graphicsPort],1,-1);
      }
      if(i<value-_minValue){
       [[NSColor controlTextColor] setFill];
       [starInRect(NSInsetRect(cell,1,1)) fill];
      }
      else if([self isEditable]){
       [[NSColor disabledControlTextColor] setFill];
       NSRectFillUsingOperation(NSMakeRect(NSMidX(cell)-1,NSMidY(cell)-1,2,2),NSCompositeSourceOver);
      }
      if([view isFlipped])
       [NSGraphicsContext restoreGraphicsState];
     }
     break;
    }
   }
}

-(void)drawWithFrame:(NSRect)frame inView:(NSView *)view {
   _controlView=view;
   [self drawInteriorWithFrame:frame inView:view];
}

-(double)tickMarkValueAtIndex:(NSInteger)index {
   if(_numberOfTickMarks<2)
    return _minValue;
   return _minValue+(_maxValue-_minValue)*index/(_numberOfTickMarks-1);
}

-(NSRect)rectOfTickMarkAtIndex:(NSInteger)index {
   return [self _pdTickMark:index inFrame:[[self controlView] bounds]];
}

@end
