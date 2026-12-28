/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <sys/param.h>
#import <AppKit/NSApplication.h>
#import <objc/runtime.h>
#import <Foundation/NSNotification.h>
#import <Foundation/NSDictionary.h>
#import <AppKit/NSAnimation.h>
#import <Foundation/NSString.h>
#import <AppKit/NSRaise.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSValue.h>
#import <Foundation/NSTimer.h>
#import <Foundation/NSRunLoop.h>

NSString * const NSAnimationProgressMarkNotification=@"NSAnimationProgressMarkNotification";

NSString *NSAnimationTriggerOrderIn=@"NSAnimationTriggerOrderIn";
NSString *NSAnimationTriggerOrderOut=@"NSAnimationTriggerOrderOut";

NSString *NSAnimationRunLoopMode=@"NSAnimationRunLoopMode";

// neither side of a start or stop link holds the other, whichever goes first takes the link with it
static char startSourceKey,stopSourceKey,startProgressKey,stopProgressKey,dependentsKey;

static float curveValue(NSAnimationCurve curve,float progress) {
   switch(curve){
    case NSAnimationEaseInOut: return progress*progress*(3-2*progress);
    case NSAnimationEaseIn:    return progress*progress;
    case NSAnimationEaseOut:   return progress*(2-progress);
    default:                   return progress;
   }
}

@implementation NSAnimation

-initWithDuration:(NSTimeInterval)duration animationCurve:(NSAnimationCurve)curve {
   _duration=duration;
   _curve=curve;
   _frameRate=10;
   _blockingMode=NSAnimationBlocking;
   _delegate=nil;
   _progressMarks=[NSMutableArray new];
   _currentValue=0;
   _runLoopModes=nil; // nil== default, modal and event tracking
   return self;
}

-(void)dealloc {
   for(NSValue *dependent in objc_getAssociatedObject(self,&dependentsKey))
    [[dependent nonretainedObjectValue] _pdSourceIsGone:self];
   [self clearStartAnimation];
   [self clearStopAnimation];
   [_progressMarks release];
   [_runLoopModes release];
   [super dealloc];
}

-copyWithZone:(NSZone *)zone {
   NSAnimation *result=NSCopyObject(self,0,zone);

   result->_currentValue=0;
   result->_currentProgress=0;
   result->_progressMarks=[_progressMarks mutableCopy];
   result->_runLoopModes=[_runLoopModes copy];
   result->_startTime=0;
   result->_isAnimating=NO;
   result->_timer=nil;

   return result;
}

-(NSTimeInterval)duration {
   return _duration;
}

-(NSAnimationCurve)animationCurve {
   return _curve;
}

-(float)frameRate {
   return _frameRate;
}

-(NSAnimationBlockingMode)animationBlockingMode {
   return _blockingMode;
}

-delegate {
   return _delegate;
}

-(NSArray *)progressMarks {
   return _progressMarks;
}

-(void)setDuration:(NSTimeInterval)interval {
   _duration=interval;
}

-(void)setAnimationCurve:(NSAnimationCurve)curve {
   _curve=curve;
}

-(void)setFrameRate:(float)fps {
   _frameRate=fps;
}

-(void)setAnimationBlockingMode:(NSAnimationBlockingMode)mode {
   _blockingMode=mode;
}

-(void)setDelegate:delegate {
   _delegate=delegate;
}

-(void)setProgressMarks:(NSArray *)marks {
   NSMutableArray *mcopy=[marks mutableCopy];
   [_progressMarks release];
   _progressMarks=mcopy;
}

-(void)addProgressMark:(NSAnimationProgress)mark {
   if(mark<0)
    mark=0;
   else if(mark>1)
    mark=1;

   NSUInteger i,count=[_progressMarks count];

   for(i=0;i<count;i++)
    if([[_progressMarks objectAtIndex:i] floatValue]>=mark)
     break;
   if(i<count && [[_progressMarks objectAtIndex:i] floatValue]==mark)
    return;
   if(_progressMarks==nil)
    _progressMarks=[NSMutableArray new];
   [_progressMarks insertObject:[NSNumber numberWithFloat:mark] atIndex:i];
}

-(void)removeProgressMark:(NSAnimationProgress)mark {
   NSInteger i=[_progressMarks count];

   while(--i>=0)
    if([[_progressMarks objectAtIndex:i] floatValue]==mark)
     [_progressMarks removeObjectAtIndex:i];
}

-(NSAnimationProgress)currentProgress {
   return _currentProgress;
}

-(float)currentValue {
   if([_delegate respondsToSelector:@selector(animation:valueForProgress:)])
    return [_delegate animation:self valueForProgress:_currentProgress];
   return curveValue(_curve,_currentProgress);
}

-(BOOL)isAnimating {
   return _isAnimating;
}

-(NSArray *)runLoopModesForAnimating {
   return _runLoopModes;
}

-(void)setCurrentProgress:(NSAnimationProgress)progress {
   _currentProgress=progress;
}

-(void)_pdSourceIsGone:(NSAnimation *)source {
   if([objc_getAssociatedObject(self,&startSourceKey) nonretainedObjectValue]==source)
    objc_setAssociatedObject(self,&startSourceKey,nil,OBJC_ASSOCIATION_RETAIN);
   if([objc_getAssociatedObject(self,&stopSourceKey) nonretainedObjectValue]==source)
    objc_setAssociatedObject(self,&stopSourceKey,nil,OBJC_ASSOCIATION_RETAIN);
}

-(void)_pdLinkTo:(NSAnimation *)source sourceKey:(char *)sourceKey progressKey:(char *)progressKey progress:(float)progress {
   NSValue        *me=[NSValue valueWithNonretainedObject:self];
   NSAnimation    *old=[objc_getAssociatedObject(self,sourceKey) nonretainedObjectValue];
   NSMutableArray *dependents;

   objc_setAssociatedObject(self,sourceKey,source!=nil?[NSValue valueWithNonretainedObject:source]:nil,OBJC_ASSOCIATION_RETAIN);
   objc_setAssociatedObject(self,progressKey,[NSNumber numberWithFloat:progress],OBJC_ASSOCIATION_RETAIN);
   if(old!=nil && [objc_getAssociatedObject(self,&startSourceKey) nonretainedObjectValue]!=old && [objc_getAssociatedObject(self,&stopSourceKey) nonretainedObjectValue]!=old)
    [objc_getAssociatedObject(old,&dependentsKey) removeObject:me];
   if(source==nil)
    return;
   dependents=objc_getAssociatedObject(source,&dependentsKey);
   if(dependents==nil){
    dependents=[NSMutableArray array];
    objc_setAssociatedObject(source,&dependentsKey,dependents,OBJC_ASSOCIATION_RETAIN);
   }
   if(![dependents containsObject:me])
    [dependents addObject:me];
}

// what lies between two progress values: marks to tell about, animations waiting for this one
-(void)_pdPassedFrom:(float)previous to:(float)progress {
   for(NSNumber *mark in [[_progressMarks copy] autorelease]){
    float value=[mark floatValue];

    if(value<=progress && (value>previous || (value==0 && previous==0 && progress>0))){
     if([_delegate respondsToSelector:@selector(animation:didReachProgressMark:)])
      [_delegate animation:self didReachProgressMark:value];
     [[NSNotificationCenter defaultCenter] postNotificationName:NSAnimationProgressMarkNotification object:self
       userInfo:[NSDictionary dictionaryWithObject:mark forKey:@"NSAnimationProgressMark"]];
    }
   }
   for(NSValue *dependent in [[objc_getAssociatedObject(self,&dependentsKey) copy] autorelease]){
    NSAnimation *other=[dependent nonretainedObjectValue];

    if([objc_getAssociatedObject(other,&startSourceKey) nonretainedObjectValue]==self){
     float at=[objc_getAssociatedObject(other,&startProgressKey) floatValue];

     if(at<=progress && (at>previous || previous==0))
      [other startAnimation];
    }
    if([objc_getAssociatedObject(other,&stopSourceKey) nonretainedObjectValue]==self){
     float at=[objc_getAssociatedObject(other,&stopProgressKey) floatValue];

     if(at<=progress && (at>previous || previous==0))
      [other stopAnimation];
    }
   }
}

-(void)clearStartAnimation {
   [self _pdLinkTo:nil sourceKey:&startSourceKey progressKey:&startProgressKey progress:0];
}

-(void)clearStopAnimation {
   [self _pdLinkTo:nil sourceKey:&stopSourceKey progressKey:&stopProgressKey progress:0];
}

-(void)_setCurrentProgressAndEndIfNeeded:(NSAnimationProgress)progress {
   if(_isAnimating){
      float previous=_currentProgress;

      progress=MAX(0.0,MIN(1.0,progress));
      [self setCurrentProgress:progress];
      if(progress>previous)
         [self _pdPassedFrom:previous to:progress];

      if(progress>=1.0 && _isAnimating){
         [self _pdFinish];
         if([_delegate respondsToSelector:@selector(animationDidEnd:)])
            [_delegate performSelector:@selector(animationDidEnd:) withObject:self];
      }
   }
}

-(void)timer:(NSTimer *)timer {
   NSTimeInterval currentTime=[NSDate timeIntervalSinceReferenceDate];
   NSTimeInterval elapsedTime=currentTime-_startTime;
   float          progress=_duration>0?elapsedTime/_duration:1;

   [self _setCurrentProgressAndEndIfNeeded:progress];
}

-(void)startAnimation {
   if(!_isAnimating){

    if([_delegate respondsToSelector:@selector(animationShouldStart:)])
     if(![_delegate animationShouldStart:self])
      return;

    NSTimeInterval interval=1.0/(_frameRate>0?_frameRate:60);

    [self retain];
    _isAnimating=YES;
    _currentProgress=0;
    _startTime=[NSDate timeIntervalSinceReferenceDate];

    switch(_blockingMode){

     case NSAnimationBlocking:
      _timer=[NSTimer timerWithTimeInterval:interval target:self selector:@selector(timer:) userInfo:nil repeats:YES];

      [[NSRunLoop currentRunLoop] addTimer:_timer forMode:NSAnimationRunLoopMode];

      while(_isAnimating)
       [[NSRunLoop currentRunLoop] runMode:NSAnimationRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:_duration]];

      [self _setCurrentProgressAndEndIfNeeded:1.0];
      break;

     // views are only drawn from the main thread here, so the threaded mode is a timer as well
     case NSAnimationNonblocking:
     case NSAnimationNonblockingThreaded:{
      NSArray *modes=[self runLoopModesForAnimating];

      if(modes==nil)
       modes=[NSArray arrayWithObjects:NSDefaultRunLoopMode,NSModalPanelRunLoopMode,NSEventTrackingRunLoopMode,nil];
      _timer=[NSTimer timerWithTimeInterval:interval target:self selector:@selector(timer:) userInfo:nil repeats:YES];
      for(NSString *mode in modes)
       [[NSRunLoop currentRunLoop] addTimer:_timer forMode:mode];
      break;
     }
   }

}

}

-(void)_pdFinish {
   if(_isAnimating){
      _isAnimating=NO;
      [_timer invalidate];
      _timer=nil;
      [self autorelease];
   }
}

// stopped before its end, an animation that ends tells animationDidEnd: instead
-(void)stopAnimation {
   if(_isAnimating){
      [self _pdFinish];
      if([_delegate respondsToSelector:@selector(animationDidStop:)])
         [_delegate animationDidStop:self];
   }
}

-(void)startWhenAnimation:(NSAnimation *)animation reachesProgress:(NSAnimationProgress)progress {
   [self _pdLinkTo:animation sourceKey:&startSourceKey progressKey:&startProgressKey progress:progress];
}

-(void)stopWhenAnimation:(NSAnimation *)animation reachesProgress:(NSAnimationProgress)progress {
   [self _pdLinkTo:animation sourceKey:&stopSourceKey progressKey:&stopProgressKey progress:progress];
}

@end
