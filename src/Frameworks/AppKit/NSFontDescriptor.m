/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <AppKit/NSFontDescriptor.h>
#import <Foundation/NSSet.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSFontManager.h>
#import <Foundation/NSString.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSValue.h>
#import <AppKit/NSRaise.h>

NSString * const NSFontNameAttribute=@"NSFontNameAttribute";
NSString * const NSFontFamilyAttribute=@"NSFontFamilyAttribute";
NSString * const NSFontSizeAttribute=@"NSFontSizeAttribute";
NSString * const NSFontMatrixAttribute=@"NSFontMatrixAttribute";
NSString * const NSFontCharacterSetAttribute=@"NSFontCharacterSetAttribute";
NSString * const NSFontTraitsAttribute=@"NSFontTraitsAttribute";
NSString * const NSFontFaceAttribute=@"NSFontFaceAttribute";
NSString * const NSFontFixedAdvanceAttribute=@"NSFontFixedAdvanceAttribute";
NSString * const NSFontVisibleNameAttribute=@"NSFontVisibleNameAttribute";

NSString * const NSFontSymbolicTrait = @"NSFontSymbolicTrait";
NSString * const NSFontWeightTrait = @"NSFontWeightTrait";

const NSFontWeight NSFontWeightUltraLight = -0.8;
const NSFontWeight NSFontWeightThin = -0.6;
const NSFontWeight NSFontWeightLight = -0.4;
const NSFontWeight NSFontWeightRegular = 0.0;
const NSFontWeight NSFontWeightMedium = 0.23;
const NSFontWeight NSFontWeightSemibold = 0.3;
const NSFontWeight NSFontWeightBold = 0.4;
const NSFontWeight NSFontWeightHeavy = 0.56;
const NSFontWeight NSFontWeightBlack = 0.62;

NSString * const NSFontSetChangedNotification = @"NSFontSetChangedNotification";
// never posted, the threshold does not change here
NSString *const NSAntialiasThresholdChangedNotification = @"NSAntialiasThresholdChangedNotification";
NSString * const NSFontWidthTrait = @"NSFontWidthTrait";
NSString * const NSFontSlantTrait = @"NSFontSlantTrait";

@implementation NSFontDescriptor : NSObject

-initWithFontAttributes:(NSDictionary *)attributes {
   _attributes=[attributes copy];
   return self;
}

-(void)dealloc {
   [_attributes release];
   [super dealloc];
}

-copyWithZone:(NSZone *)zone {
   return [self retain];
}


-(NSString *)description {
   return [NSString stringWithFormat:@"<%@ %@>",[self class],_attributes];
}

+fontDescriptorWithFontAttributes:(NSDictionary *)attributes {
   return [[[self allocWithZone:NULL] initWithFontAttributes:attributes] autorelease];
}

+fontDescriptorWithName:(NSString *)name matrix:(NSAffineTransform *)matrix {
   NSDictionary *attributes=[NSDictionary dictionaryWithObjectsAndKeys:
    name,NSFontNameAttribute,
    matrix,NSFontMatrixAttribute,
    nil];
   return [[[self allocWithZone:NULL] initWithFontAttributes:attributes] autorelease];
}

+fontDescriptorWithName:(NSString *)name size:(CGFloat)pointSize {
   NSDictionary *attributes=[NSDictionary dictionaryWithObjectsAndKeys:
    name,NSFontNameAttribute,
    [[NSNumber numberWithFloat:pointSize] stringValue],NSFontSizeAttribute,
    nil];

   return [[[self allocWithZone:NULL] initWithFontAttributes:attributes] autorelease];
}

-(NSDictionary *)fontAttributes {
   return _attributes;
}

-objectForKey:(NSString *)attributeKey {
   return [_attributes objectForKey:attributeKey];
}

-(CGFloat)pointSize {
   return [[_attributes objectForKey:NSFontSizeAttribute] floatValue];
}

-(NSAffineTransform *)matrix {
   return [_attributes objectForKey:NSFontMatrixAttribute];
}

-(NSFontSymbolicTraits)symbolicTraits {
   NSDictionary* fontTraits = [_attributes objectForKey:NSFontTraitsAttribute];
   return [[fontTraits objectForKey: NSFontSymbolicTrait] unsignedIntValue];
}

-(NSFontDescriptor *)fontDescriptorByAddingAttributes:(NSDictionary *)attributes {
   NSMutableDictionary *copy=[NSMutableDictionary dictionaryWithDictionary:_attributes];

   [copy addEntriesFromDictionary:attributes];

   return [[self class] fontDescriptorWithFontAttributes:copy];
}

-(NSFontDescriptor *)fontDescriptorWithFace:(NSString *)face {
   NSMutableDictionary *copy=[NSMutableDictionary dictionaryWithDictionary:_attributes];

   [copy setObject:face forKey:NSFontFaceAttribute];

   return [[self class] fontDescriptorWithFontAttributes:copy];
}

-(NSFontDescriptor *)fontDescriptorWithFamily:(NSString *)family {
   NSMutableDictionary *copy=[NSMutableDictionary dictionaryWithDictionary:_attributes];

   [copy setObject:family forKey:NSFontFamilyAttribute];

   return [[self class] fontDescriptorWithFontAttributes:copy];
}

-(NSFontDescriptor *)fontDescriptorWithMatrix:(NSAffineTransform *)matrix {
   NSMutableDictionary *copy=[NSMutableDictionary dictionaryWithDictionary:_attributes];

   [copy setObject:matrix forKey:NSFontMatrixAttribute];

   return [[self class] fontDescriptorWithFontAttributes:copy];
}

-(NSFontDescriptor *)fontDescriptorWithSize:(CGFloat)pointSize {
   NSMutableDictionary *copy=[NSMutableDictionary dictionaryWithDictionary:_attributes];

   [copy setObject:[NSNumber numberWithFloat:pointSize] forKey:NSFontSizeAttribute];

   return [[self class] fontDescriptorWithFontAttributes:copy];
}

-(NSFontDescriptor *)fontDescriptorWithSymbolicTraits:(NSFontSymbolicTraits)traits {
   NSMutableDictionary *copy=[NSMutableDictionary dictionaryWithDictionary:_attributes];

   NSMutableDictionary *traitsCopy = [NSMutableDictionary dictionaryWithDictionary: [_attributes objectForKey: NSFontTraitsAttribute]];
   [traitsCopy setObject: [NSNumber numberWithUnsignedInt: traits] forKey: NSFontSymbolicTrait];
   [copy setObject:traitsCopy forKey:NSFontTraitsAttribute];

   return [[self class] fontDescriptorWithFontAttributes:copy];
}

// one descriptor for each installed font that has the values this one gives for the keys, all of its keys when there are none
-(NSArray *)matchingFontDescriptorsWithMandatoryKeys:(NSSet *)keys {
   NSFontManager  *manager=[NSFontManager sharedFontManager];
   NSMutableArray *result=[NSMutableArray array];
   NSString       *name=[_attributes objectForKey:NSFontNameAttribute];
   NSString       *wantedFamily=[_attributes objectForKey:NSFontFamilyAttribute],*wantedFace=[_attributes objectForKey:NSFontFaceAttribute];
   NSFontSymbolicTraits wantedTraits=[self symbolicTraits]&(NSFontItalicTrait|NSFontBoldTrait);
   BOOL            checksTraits=[_attributes objectForKey:NSFontTraitsAttribute]!=nil;
   NSArray        *families;

#define CHECKED(key) ([keys count]==0 || [keys containsObject:key])
   if(!CHECKED(NSFontNameAttribute)) name=nil;
   if(!CHECKED(NSFontFamilyAttribute)) wantedFamily=nil;
   if(!CHECKED(NSFontFaceAttribute)) wantedFace=nil;
   if(!CHECKED(NSFontTraitsAttribute)) checksTraits=NO;
#undef CHECKED
   families=wantedFamily!=nil?[NSArray arrayWithObject:wantedFamily]:[manager availableFontFamilies];
   for(NSString *family in families)
    for(NSArray *member in [manager availableMembersOfFontFamily:family]){
     NSString             *face=[member objectAtIndex:1];
     NSFontTraitMask       mask=[[member objectAtIndex:3] unsignedIntegerValue];
     NSFontSymbolicTraits  traits=((mask&NSItalicFontMask)?NSFontItalicTrait:0)|((mask&NSBoldFontMask)?NSFontBoldTrait:0);
     NSMutableDictionary  *attributes;

     if((name!=nil && ![name isEqualToString:[member objectAtIndex:0]]) || (wantedFace!=nil && ![wantedFace isEqualToString:face]) || (checksTraits && traits!=wantedTraits))
      continue;
     attributes=[NSMutableDictionary dictionaryWithObjectsAndKeys:[member objectAtIndex:0],NSFontNameAttribute,family,NSFontFamilyAttribute,face,NSFontFaceAttribute,
      [NSDictionary dictionaryWithObject:[NSNumber numberWithUnsignedInt:traits] forKey:NSFontSymbolicTrait],NSFontTraitsAttribute,nil];
     if([_attributes objectForKey:NSFontSizeAttribute]!=nil)
      [attributes setObject:[_attributes objectForKey:NSFontSizeAttribute] forKey:NSFontSizeAttribute];
     [result addObject:[[self class] fontDescriptorWithFontAttributes:attributes]];
    }
   return result;
}

-(NSFontDescriptor *)matchingFontDescriptorWithMandatoryKeys:(NSSet *)keys {
   return [[self matchingFontDescriptorsWithMandatoryKeys:keys] firstObject];
}

@end
