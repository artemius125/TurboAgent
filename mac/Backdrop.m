#import <Foundation/Foundation.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSStringDrawing.h>
#import <AppKit/NSAttributedString.h>
static void caption(NSString *text, NSFont *font, CGFloat y){
    NSDictionary *attrs=[NSDictionary dictionaryWithObjectsAndKeys:font,NSFontAttributeName,[NSColor colorWithCalibratedRed:0.19 green:0.24 blue:0.31 alpha:1],NSForegroundColorAttributeName,nil];
    [text drawAtPoint:NSMakePoint((560-[text sizeWithAttributes:attrs].width)/2,y) withAttributes:attrs];
}
int main(void){
    NSAutoreleasePool *pool=[NSAutoreleasePool new];[NSApplication sharedApplication];
    NSImage *img=[[NSImage alloc]initWithSize:NSMakeSize(560,300)];
    [img lockFocus];
    for(int y=0;y<300;y++){
        CGFloat t=y/300.0;
        [[NSColor colorWithCalibratedRed:0.86+t*0.12 green:0.89+t*0.10 blue:0.92+t*0.08 alpha:1]setFill];
        NSRectFill(NSMakeRect(0,y,560,1));
    }
    caption(@"TurboAgent",[NSFont boldSystemFontOfSize:23],244);
    caption(@"Перетащите TurboAgent в папку «Программы»",[NSFont systemFontOfSize:14],30);
    [[NSColor colorWithCalibratedRed:0.35 green:0.46 blue:0.59 alpha:1]setFill];
    NSBezierPath *a=[NSBezierPath bezierPath];
    [a moveToPoint:NSMakePoint(239,170)];
    [a lineToPoint:NSMakePoint(298,170)];[a lineToPoint:NSMakePoint(298,184)];
    [a lineToPoint:NSMakePoint(323,164)];[a lineToPoint:NSMakePoint(298,144)];
    [a lineToPoint:NSMakePoint(298,158)];[a lineToPoint:NSMakePoint(239,158)];
    [a closePath];[a fill];[img unlockFocus];
    [[img TIFFRepresentation]writeToFile:@"build/background.tiff" atomically:YES];
    [pool drain];return 0;
}
