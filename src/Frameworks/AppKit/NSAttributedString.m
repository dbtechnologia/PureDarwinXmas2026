/* Copyright (c) 2006-2009 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSAttributedString.h>
#import <AppKit/NSFontManager.h>
#import <Foundation/NSFileWrapper.h>
#import <AppKit/NSPasteboard.h>
#import <AppKit/NSTextTableBlock.h>
#import <AppKit/NSTextTable.h>
#import <AppKit/NSTextBlock.h>
#import <AppKit/NSTextList.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSParagraphStyle.h>
#import <AppKit/NSStringDrawer.h>
#import <AppKit/NSTextAttachment.h>
#import <AppKit/NSRichTextReader.h>
#import <AppKit/NSRichTextWriter.h>
#import <AppKit/NSRaise.h>

// in NSStockAppAdditions.m
extern NSString *const NSCharacterEncodingDocumentAttribute;
@interface NSMutableAttributedString (PDDocumentReading)
- (BOOL)readFromData:(NSData *)data options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error;
- (BOOL)readFromURL:(NSURL *)url options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error;
@end

NSString * const NSFontAttributeName=@"NSFontAttributeName"; 
NSString * const NSParagraphStyleAttributeName=@"NSParagraphStyleAttributeName";
NSString * const NSForegroundColorAttributeName=@"NSForegroundColorAttributeName";
NSString * const NSBackgroundColorAttributeName=@"NSBackgroundColorAttributeName";
NSString * const NSUnderlineStyleAttributeName=@"NSUnderlineStyleAttributeName";
NSString * const NSUnderlineColorAttributeName=@"NSUnderlineColorAttributeName";
NSString * const NSAttachmentAttributeName=@"NSAttachmentAttributeName";
NSString * const NSKernAttributeName=@"NSKernAttributeName";
NSString * const NSLigatureAttributeName=@"NSLigatureAttributeName";
NSString * const NSStrikethroughStyleAttributeName=@"NSStrikethroughStyleAttributeName";
NSString * const NSStrikethroughColorAttributeName=@"NSStrikethroughColorAttributeName";
NSString * const NSObliquenessAttributeName=@"NSObliquenessAttributeName";
NSString * const NSStrokeWidthAttributeName=@"NSStrokeWidthAttributeName";
NSString * const NSStrokeColorAttributeName=@"NSStrokeColorAttributeName";
NSString * const NSBaselineOffsetAttributeName=@"NSBaselineOffsetAttributeName";
NSString * const NSSuperscriptAttributeName=@"NSSuperscriptAttributeName";
NSString * const NSLinkAttributeName=@"NSLinkAttributeName";
NSString * const NSShadowAttributeName=@"NSShadowAttributeName";
NSString * const NSExpansionAttributeName=@"NSExpansionAttributeName";
NSString * const NSCursorAttributeName=@"NSCursorAttributeName";
NSString * const NSToolTipAttributeName=@"NSToolTipAttributeName";
NSString * const NSBackgroundColorDocumentAttribute=@"NSBackgroundColorDocumentAttribute";
NSString * const NSDocumentTypeDocumentAttribute=@"DocumentType";
NSAttributedStringDocumentType const NSPlainTextDocumentType=@"NSPlainText";
NSAttributedStringDocumentType const NSHTMLTextDocumentType=@"NSHTML";
NSAttributedStringDocumentType const NSRTFTextDocumentType=@"NSRTF";
NSAttributedStringDocumentType const NSRTFDTextDocumentType=@"NSRTFD";
NSAttributedStringDocumentReadingOptionKey const NSDocumentTypeDocumentOption=@"DocumentType";
NSAttributedStringDocumentReadingOptionKey const NSCharacterEncodingDocumentOption=@"CharacterEncoding";
NSString * const NSSpellingStateAttributeName=@"NSSpellingStateAttributeName"; // temporary attribute

// the character an entity such as &amp; or &#8364; stands for, 0 when it is not known
static unsigned entityNamed(NSString *name) {
   static const struct { const char *name; unsigned character; } known[]={
    {"amp",'&'},{"lt",'<'},{"gt",'>'},{"quot",'"'},{"apos",'\''},{"nbsp",0xA0},{"copy",0xA9},{"reg",0xAE},{"trade",0x2122},
    {"hellip",0x2026},{"ndash",0x2013},{"mdash",0x2014},{"lsquo",0x2018},{"rsquo",0x2019},{"ldquo",0x201C},{"rdquo",0x201D},
    {"bull",0x2022},{"middot",0xB7},{"laquo",0xAB},{"raquo",0xBB},{"euro",0x20AC},{"deg",0xB0},{"times",0xD7}
   };
   unsigned i,value=0;

   if([name hasPrefix:@"#x"] || [name hasPrefix:@"#X"]){
    [[NSScanner scannerWithString:[name substringFromIndex:2]] scanHexInt:&value];
    return value;
   }
   if([name hasPrefix:@"#"])
    return (unsigned)MAX([[name substringFromIndex:1] intValue],0);
   for(i=0;i<sizeof(known)/sizeof(known[0]);i++)
    if([name isEqualToString:[NSString stringWithUTF8String:known[i].name]])
     return known[i].character;
   return 0;
}

static void appendCharacter(NSMutableString *result,unsigned character) {
   unichar units[2]={ (unichar)character,0 };

   if(character>0xFFFF && character<=0x10FFFF){
    units[0]=(unichar)(0xD800+((character-0x10000)>>10));
    units[1]=(unichar)(0xDC00+((character-0x10000)&0x3FF));
    [result appendString:[NSString stringWithCharacters:units length:2]];
   }
   else
    [result appendString:[NSString stringWithCharacters:units length:1]];
}

// the text of an HTML page with its line breaks, bold, italic, underline and links. No style sheets, tables or pictures
static NSAttributedString *stringFromHTML(NSString *html) {
   static NSString *const blocks=@" p div br h1 h2 h3 h4 h5 h6 li ul ol tr table blockquote pre title hr ";
   NSMutableAttributedString *result=[[[NSMutableAttributedString alloc] init] autorelease];
   NSCharacterSet *white=[NSCharacterSet whitespaceAndNewlineCharacterSet];
   NSMutableString *run=[NSMutableString string];
   NSString  *link=nil;
   NSUInteger at=0,length=[html length];
   int        bold=0,italic=0,underline=0,pre=0,heading=0;
   BOOL       space=YES;

   while(at<=length){
    unichar  c=at<length?[html characterAtIndex:at]:'<';
    NSRange  end;
    NSString *tag,*name;
    BOOL      closing;

    if(c=='&'){
     end=[html rangeOfString:@";" options:0 range:NSMakeRange(at,MIN(length-at,(NSUInteger)12))];
     unsigned character=end.length?entityNamed([html substringWithRange:NSMakeRange(at+1,end.location-at-1)]):0;

     if(character!=0){
      appendCharacter(run,character);
      at=NSMaxRange(end);
      space=NO;
      continue;
     }
    }
    if(c!='<'){
     if(!pre && [white characterIsMember:c]){
      if(!space)
       [run appendString:@" "];
      space=YES;
     }
     else {
      appendCharacter(run,c);
      space=NO;
     }
     at++;
     continue;
    }

    // a tag ends the run of text that has the same attributes
    if([run length]>0){
     NSMutableDictionary *attributes=[NSMutableDictionary dictionary];
     NSFont *font=[NSFont userFontOfSize:heading?MAX(24-3*heading,12):0];

     if(bold || heading)
      font=[[NSFontManager sharedFontManager] convertFont:font toHaveTrait:NSBoldFontMask];
     if(italic)
      font=[[NSFontManager sharedFontManager] convertFont:font toHaveTrait:NSItalicFontMask];
     if(font!=nil)
      [attributes setObject:font forKey:NSFontAttributeName];
     if(underline || link!=nil)
      [attributes setObject:[NSNumber numberWithInteger:NSUnderlineStyleSingle] forKey:NSUnderlineStyleAttributeName];
     if(link!=nil)
      [attributes setObject:link forKey:NSLinkAttributeName];
     [result appendAttributedString:[[[NSAttributedString alloc] initWithString:run attributes:attributes] autorelease]];
     [run setString:@""];
    }
    if(at>=length)
     break;
    if([html rangeOfString:@"<!--" options:NSAnchoredSearch range:NSMakeRange(at,length-at)].length){
     end=[html rangeOfString:@"-->" options:0 range:NSMakeRange(at,length-at)];
     at=end.length?NSMaxRange(end):length;
     continue;
    }
    end=[html rangeOfString:@">" options:0 range:NSMakeRange(at,length-at)];
    if(end.length==0)
     break;
    tag=[html substringWithRange:NSMakeRange(at+1,end.location-at-1)];
    at=NSMaxRange(end);
    closing=[tag hasPrefix:@"/"];
    name=closing?[tag substringFromIndex:1]:tag;
    end=[name rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:@" /\t\r\n"]];
    if(end.length)
     name=[name substringToIndex:end.location];
    name=[name lowercaseString];

    if([name isEqualToString:@"script"] || [name isEqualToString:@"style"]){
     if(!closing){
      end=[html rangeOfString:[@"</" stringByAppendingString:name] options:NSCaseInsensitiveSearch range:NSMakeRange(at,length-at)];
      at=end.length?end.location:length;
     }
    }
    else if([name isEqualToString:@"b"] || [name isEqualToString:@"strong"])
     bold=MAX(bold+(closing?-1:1),0);
    else if([name isEqualToString:@"i"] || [name isEqualToString:@"em"])
     italic=MAX(italic+(closing?-1:1),0);
    else if([name isEqualToString:@"u"])
     underline=MAX(underline+(closing?-1:1),0);
    else if([name isEqualToString:@"a"]){
     link=nil;
     end=[tag rangeOfString:@"href=" options:NSCaseInsensitiveSearch];
     if(!closing && end.length && NSMaxRange(end)<[tag length]){
      unichar   quote=[tag characterAtIndex:NSMaxRange(end)];
      NSString *rest=[tag substringFromIndex:NSMaxRange(end)];

      if(quote=='"' || quote=='\'')
       link=[[[rest substringFromIndex:1] componentsSeparatedByString:[NSString stringWithCharacters:&quote length:1]] objectAtIndex:0];
      else
       link=[[rest componentsSeparatedByString:@" "] objectAtIndex:0];
     }
    }
    else if([blocks rangeOfString:[NSString stringWithFormat:@" %@ ",name]].length){
     if([name isEqualToString:@"pre"])
      pre=!closing;
     if([name length]==2 && [name hasPrefix:@"h"] && ![name isEqualToString:@"hr"])
      heading=closing?0:[[name substringFromIndex:1] intValue];
     if([result length]>0 && ([name isEqualToString:@"br"] || ![[result string] hasSuffix:@"\n"]))
      [run appendString:@"\n"];
     if([name isEqualToString:@"li"] && !closing)
      [run appendFormat:@"%C ",(unichar)0x2022];
     space=YES;
    }
   }
   return result;
}

@implementation NSAttributedString(NSAttributedString_AppKit)

#pragma mark -
#pragma mark Creating an NSAttributedString

+(NSAttributedString *)attributedStringWithAttachment:(NSTextAttachment *)attachment {
   unichar       unicode=NSAttachmentCharacter;
   NSString     *string=[NSString stringWithCharacters:&unicode length:1];
   NSDictionary *attributes=[NSDictionary dictionaryWithObject:attachment forKey:NSAttachmentAttributeName];
   
   return [[[self alloc] initWithString:string attributes:attributes] autorelease];
}

// the document readers are NSMutableAttributedString's, the result is copied into this one
-initWithData:(NSData *)data options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error {
   NSMutableAttributedString *text=[[[NSMutableAttributedString alloc] init] autorelease];

   if(![text readFromData:data options:options documentAttributes:attributes error:error]){
    [self release];
    return nil;
   }
   return [self initWithAttributedString:text];
}

// no reader for the binary format of Word, the text is refused as an unreadable file is
-initWithDocFormat:(NSData *)werd documentAttributes:(NSDictionary **)attributes {
   [self release];
   return nil;
}

-initWithHTML:(NSData *)html baseURL:(NSURL *)url documentAttributes:(NSDictionary **)attributes {
   return [self initWithHTML:html options:nil documentAttributes:attributes];
}

-initWithHTML:(NSData *)html documentAttributes:(NSDictionary **)attributes {
   return [self initWithHTML:html options:nil documentAttributes:attributes];
}

-initWithHTML:(NSData *)html options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes {
   NSNumber *encoding=[options objectForKey:NSCharacterEncodingDocumentOption];
   NSString *text=nil;

   if(encoding!=nil)
    text=[[[NSString alloc] initWithData:html encoding:[encoding unsignedIntegerValue]] autorelease];
   if(text==nil)
    text=[[[NSString alloc] initWithData:html encoding:NSUTF8StringEncoding] autorelease];
   if(text==nil)
    text=[[[NSString alloc] initWithData:html encoding:NSWindowsCP1252StringEncoding] autorelease];
   if(html==nil || text==nil){
    [self release];
    return nil;
   }
   if(attributes!=NULL)
    *attributes=[NSDictionary dictionaryWithObject:NSHTMLTextDocumentType forKey:NSDocumentTypeDocumentAttribute];
   return [self initWithAttributedString:stringFromHTML(text)];
}

-initWithPath:(NSString *)path documentAttributes:(NSDictionary **)attributes {
   NSAttributedString *string=[NSRichTextReader attributedStringWithContentsOfFile:path];
   if(string==nil){
    [self release];
    return nil;
   }
   return [self initWithAttributedString:string];
}

-initWithRTF:(NSData *)rtf documentAttributes:(NSDictionary **)attributes {
    NSAttributedString *string=[NSRichTextReader attributedStringWithData:rtf];
    if(string==nil){
        [self release];
        return nil;
    }
    return [self initWithAttributedString:string];
}

-initWithRTFD:(NSData *)rtfd documentAttributes:(NSDictionary **)attributes {
   // the flattened form only exists for wrappers made here, RTFDFromRange: writes plain RTF
   return [self initWithRTF:rtfd documentAttributes:attributes];
}

-initWithRTFDFileWrapper:(NSFileWrapper *)wrapper documentAttributes:(NSDictionary **)attributes {
   NSString *directory;
   NSAttributedString *text=nil;

   if([wrapper isRegularFile])
    return [self initWithRTF:[wrapper regularFileContents] documentAttributes:attributes];

   // the reader finds pictures by path
   directory=[NSTemporaryDirectory() stringByAppendingPathComponent:[[[NSProcessInfo processInfo] globallyUniqueString] stringByAppendingPathExtension:@"rtfd"]];
   if([wrapper writeToFile:directory atomically:NO updateFilenames:NO])
    text=[NSRichTextReader attributedStringWithContentsOfFile:directory];
   // a wrapper reads its file when it is first asked, which has to be before the file goes away
   for(NSUInteger at=0;at<[text length];){
    NSRange        range;
    NSFileWrapper *file=[[text attribute:NSAttachmentAttributeName atIndex:at effectiveRange:&range] fileWrapper];

    if([file isRegularFile])
     [file regularFileContents];
    at=NSMaxRange(range);
   }
   [[NSFileManager defaultManager] removeItemAtPath:directory error:NULL];
   if(text==nil){
    [self release];
    return nil;
   }
   return [self initWithAttributedString:text];
}

-initWithURL:(NSURL *)url documentAttributes:(NSDictionary **)attributes {
   return [self initWithURL:url options:nil documentAttributes:attributes error:NULL];
}

-initWithURL:(NSURL *)url options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error {
   NSMutableAttributedString *text=[[[NSMutableAttributedString alloc] init] autorelease];

   if(![text readFromURL:url options:options documentAttributes:attributes error:error]){
    [self release];
    return nil;
   }
   return [self initWithAttributedString:text];
}

#pragma mark -
#pragma mark Retrieving Font Attribute Information

-(BOOL)containsAttachments {
	unichar attachment=NSAttachmentCharacter;

	return [[self string] rangeOfString:[NSString stringWithCharacters:&attachment length:1]].length>0;
}

-(NSDictionary *)fontAttributesInRange:(NSRange)range {
	NSMutableDictionary *result;

	if(range.length==0 || range.location>=[self length])
		return [NSDictionary dictionary];
	// everything but what belongs to the paragraph or to an attachment
	result=[[[self attributesAtIndex:range.location effectiveRange:NULL] mutableCopy] autorelease];
	[result removeObjectForKey:NSParagraphStyleAttributeName];
	[result removeObjectForKey:NSAttachmentAttributeName];
	return result;
}

-(NSDictionary *)rulerAttributesInRange:(NSRange)range {
	id style=nil;

	if(range.length>0 && range.location<[self length])
		style=[self attribute:NSParagraphStyleAttributeName atIndex:range.location effectiveRange:NULL];
	return style!=nil?[NSDictionary dictionaryWithObject:style forKey:NSParagraphStyleAttributeName]:[NSDictionary dictionary];
}

#pragma mark -
#pragma mark Calculating Linguistic Units

-(NSRange)doubleClickAtIndex:(NSUInteger)location {
	NSRange   result=NSMakeRange(location,0);
	NSString *string=[self string];
	NSUInteger  length=[string length];
	unichar   character=[string characterAtIndex:location];
	NSCharacterSet *set;
	BOOL      expand=NO;
	
	set=[NSCharacterSet alphanumericCharacterSet];
	if([set characterIsMember:character])
		expand=YES;
	else {
		set=[NSCharacterSet whitespaceCharacterSet];
		if([set characterIsMember:character])
			expand=YES;
	}
	
	if(expand){
		for(;result.location!=0;result.location--,result.length++) {
			if(![set characterIsMember:[string characterAtIndex:result.location-1]])
				break;
		}
		
		for(;NSMaxRange(result)<length;result.length++){
			if(![set characterIsMember:[string characterAtIndex:NSMaxRange(result)]])
				break;
		}
	}
	else if(location<length)
		result.length=1;
	
	return result;
}

-(NSUInteger)lineBreakBeforeIndex:(NSUInteger)index withinRange:(NSRange)range {
	NSString	   *string=[self string];
	NSCharacterSet *white=[NSCharacterSet whitespaceAndNewlineCharacterSet];
	NSUInteger	  at=MIN(index,[string length]);

	// a line may start after white space or a hyphen
	while(at>range.location){
		unichar before=[string characterAtIndex:at-1];

		if((before=='-' || [white characterIsMember:before]) && (at==[string length] || ![white characterIsMember:[string characterAtIndex:at]]))
			return at;
		at--;
	}
	return NSNotFound;
}

-(NSUInteger)lineBreakByHyphenatingBeforeIndex:(NSUInteger)index withinRange:(NSRange)range {
	// there are no hyphenation dictionaries
	return NSNotFound;
}

/* as usual, the documentation says one thing and the system behaves differently, this is the way i think it should work... (dwy 5/11/2003) */
-(NSUInteger)nextWordFromIndex:(NSUInteger)location forward:(BOOL)forward {
    NSCharacterSet *alpha = [NSCharacterSet alphanumericCharacterSet];
    NSString *string = [self string];
    NSInteger i = location, length = [self length];
    enum {
        STATE_INIT,	// skipping all whitespace
        STATE_ALNUM,	// body of word
        STATE_SPACE	// word delimiter
    } state = STATE_ALNUM;
	
    if (location == 0 && forward == NO) {
		//        NSLog(@"sanity check: location == 0 && forward == NO");
        return location;
    }
    if (location >= [self length]) {
		//        NSLog(@"sanity check: location >= [self length] && forward == YES");
        if (forward == YES)
            return [self length];
        else
            location = [self length]-1;
    }
	
    if (forward) {
        if (![alpha characterIsMember:[string characterAtIndex:location]])
            state = STATE_INIT;
        
        for (; i < length; ++i) {
            unichar ch = [string characterAtIndex:i];
            switch (state) {
                case STATE_INIT:
                    if (![alpha characterIsMember:ch])
                        state = STATE_ALNUM;
                    break;
                case STATE_ALNUM:
                    if ([alpha characterIsMember:ch])
                        state = STATE_SPACE;
                    break;
                case STATE_SPACE:
                    if (![alpha characterIsMember:ch])
                        return i;
            }
        }
		
        return length;
    }
    else {
        i--;
        if (![alpha characterIsMember:[string characterAtIndex:location]])
            state = STATE_INIT;
		
        for (; i >= 0; i--) {
            unichar ch = [string characterAtIndex:i];
            switch (state) {
                case STATE_INIT:
                    if (![alpha characterIsMember:ch])
                        state = STATE_ALNUM;
                    break;
                case STATE_ALNUM:
                    if ([alpha characterIsMember:ch])
                        state = STATE_SPACE;
                    break;
                case STATE_SPACE:
                    if (![alpha characterIsMember:ch])
                        return i+1;
            }
        }
		
        return 0;
    }
	
    return NSNotFound;
}

#pragma mark -
#pragma mark Calculating Ranges

// the paragraphs around index that have object in the paragraph style's array, given by key
-(NSRange)_pdRangeOf:object key:(NSString *)key atIndex:(NSUInteger)index {
   NSString  *string=[self string];
   NSUInteger length=[string length];
   NSRange    result,next;

   if(index>=length || object==nil)
    return NSMakeRange(NSNotFound,0);
   next=result=[string paragraphRangeForRange:NSMakeRange(index,0)];
   if(![self _pdParagraph:next.location has:object key:key])
    return NSMakeRange(NSNotFound,0);
   while(result.location>0){
    next=[string paragraphRangeForRange:NSMakeRange(result.location-1,0)];
    if(![self _pdParagraph:next.location has:object key:key])
     break;
    result=NSUnionRange(result,next);
   }
   while(NSMaxRange(result)<length){
    next=[string paragraphRangeForRange:NSMakeRange(NSMaxRange(result),0)];
    if(![self _pdParagraph:next.location has:object key:key])
     break;
    result=NSUnionRange(result,next);
   }
   return result;
}

-(BOOL)_pdParagraph:(NSUInteger)location has:object key:(NSString *)key {
   NSParagraphStyle *style=[self attribute:NSParagraphStyleAttributeName atIndex:location effectiveRange:NULL];

   if(![key isEqualToString:@"table"])
    return [[style valueForKey:key] indexOfObjectIdenticalTo:object]!=NSNotFound && [style valueForKey:key]!=nil;
   for(NSTextBlock *block in [style textBlocks])
    if([block isKindOfClass:[NSTextTableBlock class]] && [(NSTextTableBlock *)block table]==object)
     return YES;
   return NO;
}

-(NSInteger)itemNumberInTextList:(NSTextList *)list atIndex:(NSUInteger)index {
   NSRange    range=[self rangeOfTextList:list atIndex:index],paragraph;
   NSUInteger at;
   NSInteger  result=0;

   if(range.location==NSNotFound)
    return 0;
   // items of a list inside this one do not count
   for(at=range.location;at<NSMaxRange(range) && at<=index;at=NSMaxRange(paragraph)){
    NSArray *lists=[[self attribute:NSParagraphStyleAttributeName atIndex:at effectiveRange:NULL] textLists];

    paragraph=[[self string] paragraphRangeForRange:NSMakeRange(at,0)];
    if([lists lastObject]==list)
     result++;
   }
   return result;
}

-(NSRange)rangeOfTextBlock:(NSTextBlock *)block atIndex:(NSUInteger)index {
   return [self _pdRangeOf:block key:@"textBlocks" atIndex:index];
}

-(NSRange)rangeOfTextList:(NSTextList *)list atIndex:(NSUInteger)index {
   return [self _pdRangeOf:list key:@"textLists" atIndex:index];
}

-(NSRange)rangeOfTextTable:(NSTextTable *)table atIndex:(NSUInteger)index {
   return [self _pdRangeOf:table key:@"table" atIndex:index];
}

#pragma mark -
#pragma mark Generating Data

-(NSFileWrapper *)RTFDFileWrapperFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes {
   NSMutableDictionary *type=[NSMutableDictionary dictionaryWithDictionary:attributes!=nil?attributes:[NSDictionary dictionary]];

   [type setObject:NSRTFDTextDocumentType forKey:NSDocumentTypeDocumentAttribute];
   return [self fileWrapperFromRange:range documentAttributes:type error:NULL];
}

-(NSData *)RTFDFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes {
    return [NSRichTextWriter dataWithAttributedString: self range:range];
}

-(NSData *)RTFFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes {
    return [NSRichTextWriter dataWithAttributedString: self range:range];
}


// RTF through the RTF writer, plain text in the encoding the attributes name (UTF-8 by default)
-(NSData *)dataFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes error:(NSError **)error {
   NSString *type=[attributes objectForKey:NSDocumentTypeDocumentAttribute];
   NSData   *data=nil;

   if(type==nil || [type isEqualToString:NSRTFTextDocumentType])
    data=[self RTFFromRange:range documentAttributes:attributes];
   else if([type isEqualToString:NSPlainTextDocumentType]){
    NSNumber *encoding=[attributes objectForKey:NSCharacterEncodingDocumentAttribute];

    data=[[[self string] substringWithRange:range] dataUsingEncoding:encoding?[encoding unsignedIntegerValue]:NSUTF8StringEncoding];
   }
   if(data==nil && error!=NULL)
    *error=[NSError errorWithDomain:NSCocoaErrorDomain code:66062 userInfo:nil];
   return data;
}

-(NSData *)docFormatFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes {
   return nil;
}

// RTFD is a directory holding TXT.rtf, every other type a single file
-(NSFileWrapper *)fileWrapperFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes error:(NSError **)error {
   NSString *type=[attributes objectForKey:NSDocumentTypeDocumentAttribute];
   NSData   *data;

   if([type isEqualToString:NSRTFDTextDocumentType]){
    NSFileWrapper *rtf=[[[NSFileWrapper alloc] initRegularFileWithContents:[self RTFFromRange:range documentAttributes:attributes]] autorelease];

    [rtf setPreferredFilename:@"TXT.rtf"];
    return [[[NSFileWrapper alloc] initDirectoryWithFileWrappers:[NSDictionary dictionaryWithObject:rtf forKey:@"TXT.rtf"]] autorelease];
   }
   if((data=[self dataFromRange:range documentAttributes:attributes error:error])==nil)
    return nil;
   return [[[NSFileWrapper alloc] initRegularFileWithContents:data] autorelease];
}

#pragma mark -
#pragma mark Getting the Bounding Rectangle of Rendered Strings

#pragma mark -
#pragma mark Testing String Data Sources

+ (NSArray*)textTypes
{
	return [NSArray arrayWithObjects:@"public.plain-text",@"public.rtf",@"com.apple.rtfd",@"public.html",nil];
}

+ (NSArray*)textUnfilteredTypes
{
	return [self textTypes];
}

#pragma mark -
#pragma mark Deprecated in 10.5

+(NSArray *)textFileTypes {
	return [NSArray arrayWithObjects:@"txt",@"text",@"rtf",@"rtfd",@"html",@"htm",nil];
}

+(NSArray *)textPasteboardTypes {
	return [NSArray arrayWithObjects:NSStringPboardType,NSRTFPboardType,NSRTFDPboardType,NSHTMLPboardType,nil];
}

+(NSArray *)textUnfilteredFileTypes {
	return [self textFileTypes];
}

+(NSArray *)textUnfilteredPasteboardTypes {
	return [self textPasteboardTypes];
}


@end

#pragma mark -
#pragma mark Private

NSFont *NSFontAttributeInDictionary(NSDictionary *dictionary) {
   NSFont *font=[dictionary objectForKey:NSFontAttributeName];

   // a CTFont stands in for an NSFont on macOS (toll-free bridged), Qt puts them in its attributes: the NSFont of the same
   // face and size takes its place, as the text system only knows NSFont
   if(font!=nil && ![font isKindOfClass:[NSFont class]] && [font respondsToSelector:@selector(copyName)] &&
      [font respondsToSelector:@selector(pointSize)]){
    NSString *name=[(id)font performSelector:@selector(copyName)];
    CGFloat   size=[(NSFont *)font pointSize];

    font=[NSFont fontWithName:name size:size];
    [name release];
   }
   if(font==nil)
    font=[NSFont fontWithName:@"Inter-Regular" size:12.0];

   return font;
}

NSColor *NSForegroundColorAttributeInDictionary(NSDictionary *dictionary) {
   NSColor *color=[dictionary objectForKey:NSForegroundColorAttributeName];

   if(color==nil)
    color=[NSColor blackColor];

   return color;
}

NSParagraphStyle *NSParagraphStyleAttributeInDictionary(NSDictionary *dictionary) {
   NSParagraphStyle  *style=[dictionary objectForKey:NSParagraphStyleAttributeName];

   if(style==nil)
    style=[NSParagraphStyle defaultParagraphStyle];

   return style;
}

NSString * const NSMarkedClauseSegmentAttributeName=@"NSMarkedClauseSegment";
NSString * const NSTextInputReplacementRangeAttributeName=@"NSTextInputReplacementRangeAttributeName";
NSString * const NSVerticalGlyphFormAttributeName=@"NSVerticalGlyphForm";
