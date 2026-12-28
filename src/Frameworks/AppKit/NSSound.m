/* Copyright (c) 2006-2008 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSSound.h>
#import <Foundation/NSString.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSPathUtilities.h>
#import <Foundation/NSFileManager.h>
#import <Foundation/NSEnumerator.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSMutableDictionary.h>
#import <Foundation/NSData.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSURL.h>
#if defined(__APPLE__)
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#endif

@protocol PDSoundDelegate
-(void)sound:(NSSound *)sound didFinishPlaying:(BOOL)finished;
@end

static NSMutableDictionary *sSounds=nil;

#if defined(__APPLE__)
// AudioToolbox's sound player (struct pdSoundPlayer in PDSound.h there), loaded when the first sound plays: most apps never play one
typedef struct pdSound *PDSoundRef;

static struct {
   PDSoundRef (*create)(const void *,size_t);
   PDSoundRef (*createWithFile)(const char *);
   void (*dispose)(PDSoundRef);
   void (*setFinishedProc)(PDSoundRef,void (*)(PDSoundRef,void *),void *);
   unsigned char (*play)(PDSoundRef);
   unsigned char (*pause)(PDSoundRef);
   unsigned char (*resume)(PDSoundRef);
   unsigned char (*stop)(PDSoundRef);
   unsigned char (*isPlaying)(PDSoundRef);
   void (*setVolume)(PDSoundRef,float);
   void (*setLoops)(PDSoundRef,unsigned char);
   double (*duration)(PDSoundRef);
   double (*currentTime)(PDSoundRef);
   void (*setCurrentTime)(PDSoundRef,double);
} sPlayer;

static BOOL pdLoadPlayer(void) {
   static BOOL loaded=NO;
   static dispatch_once_t once;

   dispatch_once(&once,^{
    void *toolbox=dlopen("/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox",RTLD_LAZY);
    int32_t (*getProperty)(uint32_t,uint32_t,const void *,uint32_t *,void *)=toolbox!=NULL?dlsym(toolbox,"AudioFormatGetProperty"):NULL;
    uint32_t size=sizeof(sPlayer);

    // kPDAudioFormatProperty_SoundPlayer
    loaded=getProperty!=NULL && getProperty('pdsp',0,NULL,&size,&sPlayer)==0 && size==sizeof(sPlayer);
   });
   return loaded;
}
#endif

@implementation NSSound {
   NSString *_path;
   NSData   *_data;
   NSString *_name;
   id        _delegate;
   float     _volume;
   BOOL      _loops;
#if defined(__APPLE__)
   PDSoundRef _player;
   // held by itself while it plays, so that a sound nobody keeps is heard to its end
   BOOL       _playing;
#endif
}

+(NSArray *)soundUnfilteredFileTypes {
   return [NSArray arrayWithObjects:@"aiff",@"aif",@"aifc",@"wav",@"caf",@"au",@"snd",nil];
}

// the app's own sounds, then the Sounds directory of the user, the machine and the system
+(NSSound *)soundNamed:(NSString *)name {
   if([name length]==0)
    return nil;

   @synchronized(self) {
    NSSound *sound=[sSounds objectForKey:name];

    if(sound!=nil)
     return sound;

    NSString *path=[[NSBundle mainBundle] pathForSoundResource:name];
    NSFileManager *manager=[NSFileManager defaultManager];

    for(NSString *library in NSSearchPathForDirectoriesInDomains(NSLibraryDirectory,NSAllDomainsMask,YES)){
     NSString *base=[[library stringByAppendingPathComponent:@"Sounds"] stringByAppendingPathComponent:name];

     if(path==nil && [[name pathExtension] length]>0 && [manager fileExistsAtPath:base])
      path=base;
     for(NSString *type in [self soundUnfilteredFileTypes]){
      NSString *candidate=[base stringByAppendingPathExtension:type];

      if(path==nil && [manager fileExistsAtPath:candidate])
       path=candidate;
     }
    }
    if(path==nil)
     return nil;

    sound=[[[NSSound alloc] initWithContentsOfFile:path byReference:YES] autorelease];
    [sound setName:name];
    return sound;
   }
}

-(id)initWithContentsOfURL:(NSURL *)url byReference:(BOOL)byReference {
   return [self initWithContentsOfFile:[url path] byReference:byReference];
}

// the file is read at the first play, by then a format with no reader here only makes that play fail
-(id)initWithContentsOfFile:(NSString *)path byReference:(BOOL)byReference {
   if((self=[super init])==nil)
    return nil;
   _volume=1;
   if(path==nil || ![[NSFileManager defaultManager] isReadableFileAtPath:path]){
    [self release];
    return nil;
   }
   _path=[path copy];
   if(!byReference)
    _data=[[NSData alloc] initWithContentsOfFile:path];
   return self;
}

-(id)initWithData:(NSData *)data {
   if((self=[super init])==nil)
    return nil;
   _volume=1;
   if([data length]==0){
    [self release];
    return nil;
   }
   _data=[data copy];
   return self;
}

-(void)dealloc {
#if defined(__APPLE__)
   if(_player!=NULL)
    sPlayer.dispose(_player);
#endif
   [_path release];
   [_data release];
   [_name release];
   [super dealloc];
}

-(NSString *)name {
   return _name;
}

// a named sound stays for +soundNamed:, a name belongs to one sound
-(BOOL)setName:(NSString *)name {
   @synchronized([NSSound class]) {
    if(name!=nil && [sSounds objectForKey:name]!=nil)
     return [sSounds objectForKey:name]==self;
    if(sSounds==nil)
     sSounds=[[NSMutableDictionary alloc] init];

    [[self retain] autorelease];
    if(_name!=nil)
     [sSounds removeObjectForKey:_name];
    [_name release];
    _name=[name copy];
    if(_name!=nil)
     [sSounds setObject:self forKey:_name];
   }
   return YES;
}

-(id)delegate {
   return _delegate;
}

-(void)setDelegate:(id)delegate {
   _delegate=delegate;
}

#if defined(__APPLE__)
// the end of a play on the main thread, by the player reaching it or by -stop
-(void)_pdEnded:(BOOL)finished {
   if(!_playing)
    return;
   _playing=NO;
   if([_delegate respondsToSelector:@selector(sound:didFinishPlaying:)])
    [_delegate sound:self didFinishPlaying:finished];
   [self release];
}

static void pdSoundFinished(PDSoundRef player,void *data) {
   NSSound *sound=data;

   dispatch_async(dispatch_get_main_queue(),^{
    // played again since then, that play has its own end
    if(!sPlayer.isPlaying(player))
     [sound _pdEnded:YES];
   });
}

-(PDSoundRef)_pdPlayer {
   if(_player==NULL && pdLoadPlayer()){
    _player=_data!=nil?sPlayer.create([_data bytes],[_data length]):sPlayer.createWithFile([_path fileSystemRepresentation]);
    if(_player!=NULL){
     sPlayer.setVolume(_player,_volume);
     sPlayer.setLoops(_player,_loops);
     sPlayer.setFinishedProc(_player,pdSoundFinished,self);
    }
   }
   return _player;
}

-(BOOL)play {
   if([self _pdPlayer]==NULL || !sPlayer.play(_player))
    return NO;
   if(!_playing){
    _playing=YES;
    [self retain];
   }
   return YES;
}

-(BOOL)pause {
   return _player!=NULL && sPlayer.pause(_player);
}

-(BOOL)resume {
   return _player!=NULL && sPlayer.resume(_player);
}

-(BOOL)stop {
   if(_player==NULL || !sPlayer.stop(_player))
    return NO;
   [self _pdEnded:NO];
   return YES;
}

-(BOOL)isPlaying {
   return _player!=NULL && sPlayer.isPlaying(_player);
}

-(NSTimeInterval)duration {
   return [self _pdPlayer]!=NULL?sPlayer.duration(_player):0;
}

-(NSTimeInterval)currentTime {
   return _player!=NULL?sPlayer.currentTime(_player):0;
}

-(void)setCurrentTime:(NSTimeInterval)seconds {
   if([self _pdPlayer]!=NULL)
    sPlayer.setCurrentTime(_player,seconds);
}

-(void)setVolume:(float)volume {
   _volume=volume;
   if(_player!=NULL)
    sPlayer.setVolume(_player,volume);
}

-(void)setLoops:(BOOL)loops {
   _loops=loops;
   if(_player!=NULL)
    sPlayer.setLoops(_player,loops);
}
#else
// no sound player on this platform
-(BOOL)play {
   return NO;
}

-(BOOL)pause {
   return NO;
}

-(BOOL)resume {
   return NO;
}

-(BOOL)stop {
   return NO;
}

-(BOOL)isPlaying {
   return NO;
}

-(NSTimeInterval)duration {
   return 0;
}

-(NSTimeInterval)currentTime {
   return 0;
}

-(void)setCurrentTime:(NSTimeInterval)seconds {
}

-(void)setVolume:(float)volume {
   _volume=volume;
}

-(void)setLoops:(BOOL)loops {
   _loops=loops;
}
#endif

-(float)volume {
   return _volume;
}

-(BOOL)loops {
   return _loops;
}

@end

@implementation NSBundle(NSSound)

-(NSString *)pathForSoundResource:(NSString *)name {
   NSArray *types=[NSSound soundUnfilteredFileTypes];
   NSInteger      i,count=[types count];

   for(i=0;i<count;i++){
    NSString *type=[types objectAtIndex:i];
    NSString *path=[self pathForResource:name ofType:type];

    if(path!=nil)
     return path;
   }

   return nil;
}

@end

