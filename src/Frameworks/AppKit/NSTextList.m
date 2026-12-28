/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <AppKit/NSTextList.h>
#import <Foundation/NSString.h>
#import <AppKit/NSRaise.h>

static NSString *alphabetic(NSInteger number,unichar first) {
   NSString *result=@"";

   for(;number>0;number=(number-1)/26)
    result=[[NSString stringWithFormat:@"%C",(unichar)(first+(number-1)%26)] stringByAppendingString:result];
   return result;
}

static NSString *roman(NSInteger number) {
   static const struct { int value; const char *text; } parts[]={
    {1000,"m"},{900,"cm"},{500,"d"},{400,"cd"},{100,"c"},{90,"xc"},{50,"l"},{40,"xl"},{10,"x"},{9,"ix"},{5,"v"},{4,"iv"},{1,"i"}
   };
   NSMutableString *result=[NSMutableString string];
   int              i;

   if(number<=0 || number>=4000)
    return [NSString stringWithFormat:@"%ld",(long)number];
   for(i=0;i<13;i++)
    for(;number>=parts[i].value;number-=parts[i].value)
     [result appendFormat:@"%s",parts[i].text];
   return result;
}

static NSString *markerNamed(NSString *name,NSInteger number) {
   if([name isEqualToString:@"decimal"])     return [NSString stringWithFormat:@"%ld",(long)number];
   if([name isEqualToString:@"octal"])       return [NSString stringWithFormat:@"%lo",(long)number];
   if([name isEqualToString:@"lower-hexadecimal"] || [name isEqualToString:@"hexadecimal"]) return [NSString stringWithFormat:@"%lx",(long)number];
   if([name isEqualToString:@"upper-hexadecimal"]) return [NSString stringWithFormat:@"%lX",(long)number];
   if([name isEqualToString:@"lower-alpha"] || [name isEqualToString:@"lower-latin"]) return alphabetic(number,'a');
   if([name isEqualToString:@"upper-alpha"] || [name isEqualToString:@"upper-latin"]) return alphabetic(number,'A');
   if([name isEqualToString:@"lower-roman"]) return roman(number);
   if([name isEqualToString:@"upper-roman"]) return [roman(number) uppercaseString];
   if([name isEqualToString:@"disc"])        return [NSString stringWithFormat:@"%C",(unichar)0x2022];
   if([name isEqualToString:@"circle"])      return [NSString stringWithFormat:@"%C",(unichar)0x25E6];
   if([name isEqualToString:@"square"])      return [NSString stringWithFormat:@"%C",(unichar)0x25AA];
   if([name isEqualToString:@"box"])         return [NSString stringWithFormat:@"%C",(unichar)0x25A1];
   if([name isEqualToString:@"diamond"])     return [NSString stringWithFormat:@"%C",(unichar)0x25C6];
   if([name isEqualToString:@"check"])       return [NSString stringWithFormat:@"%C",(unichar)0x2713];
   if([name isEqualToString:@"hyphen"])      return [NSString stringWithFormat:@"%C",(unichar)0x2043];
   return @"";
}

@implementation NSTextList

-initWithMarkerFormat:(NSString *)format options:(NSUInteger)options {
   _markerFormat=[format copy];
   _options=options;
   return self;
}

-(void)dealloc {
   [_markerFormat release];
   [super dealloc];
}

-(NSString *)markerFormat {
   return _markerFormat;
}

-(NSUInteger)listOptions {
   return _options;
}

-(NSString *)markerForItemNumber:(NSInteger)index {
   NSMutableString *result=[NSMutableString string];
   NSUInteger       at=0,length=[_markerFormat length];

   // text with the kind of number or bullet in braces, such as "({decimal})"
   while(at<length){
    NSRange open=[_markerFormat rangeOfString:@"{" options:0 range:NSMakeRange(at,length-at)];
    NSRange close=open.length?[_markerFormat rangeOfString:@"}" options:0 range:NSMakeRange(open.location,length-open.location)]:open;

    if(open.length==0 || close.length==0){
     [result appendString:[_markerFormat substringFromIndex:at]];
     break;
    }
    [result appendString:[_markerFormat substringWithRange:NSMakeRange(at,open.location-at)]];
    [result appendString:markerNamed([_markerFormat substringWithRange:NSMakeRange(open.location+1,close.location-open.location-1)],index)];
    at=NSMaxRange(close);
   }
   return result;
}

@end
