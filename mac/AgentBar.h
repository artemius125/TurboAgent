/* Native controls stay outside the PTY. In particular, resuming an old
   conversation never writes into an active shell or permission prompt. */
#import <AppKit/NSGradient.h>
#import <AppKit/NSButton.h>
#import <AppKit/NSPopUpButton.h>
#import <Foundation/NSDateFormatter.h>
#import <Foundation/NSFileManager.h>
#include <sys/stat.h>
#include "../cJSON.h"
#define TA_BAR_HEIGHT 39
@interface TAAgentBar : NSView {
    NSButton *project,*chat,*folder,*historyButton,*tools,*settings;
}
-(void)setProjectPath:(NSString*)path;
@end

@implementation TAAgentBar
-(BOOL)isOpaque{return YES;}
-(void)drawRect:(NSRect)dirty{
    NSRect b=[self bounds];
    BOOL on=[[self window]isKeyWindow];
    NSGradient *g=[[NSGradient alloc]initWithStartingColor:[NSColor colorWithCalibratedWhite:on?0.68:0.81 alpha:1]
                                             endingColor:[NSColor colorWithCalibratedWhite:on?0.84:0.92 alpha:1]];
    [g drawInRect:b angle:90];[g release];
    [[NSColor colorWithCalibratedWhite:0.39 alpha:1]setFill];
    NSRectFill(NSMakeRect(0,0,NSWidth(b),1));
}
-(NSButton*)control:(NSString*)name icon:(NSString*)symbol target:(id)target action:(SEL)action hint:(NSString*)hint{
    NSButton *b=[[[NSButton alloc]initWithFrame:NSMakeRect(0,6,100,26)]autorelease];
    [b setBezelStyle:NSTexturedRoundedBezelStyle];[b setFont:[NSFont systemFontOfSize:12]];
    [b setTitle:name];[b setToolTip:hint];[b setTarget:target];[b setAction:action];
    NSImage *img=[[NSImage imageNamed:symbol]copy];
    if(img){
        [img setSize:NSMakeSize(16,16)];[b setImage:img];[img release];[b setImagePosition:NSImageLeft];
    }
    [self addSubview:b];return b;
}
-(void)arrange{
    CGFloat width=NSWidth([self bounds]);
    BOOL shortBar=width<750;
    NSButton *items[]={project,chat,historyButton,tools,settings};
    CGFloat sizes[]={103,132,103,135,109};
    NSString *shortNames[]={@"Папка",@"+",@"Лог",@"Гид",@"Вид"};
    NSString *names[]={@"Проект…",@"Новый диалог",@"История",@"Инструменты",@"Настройки"};
    for(int i=0;i<5;i++){
        NSButton *b=items[i];
        BOOL icon=shortBar&&[b image]!=nil;
        [b setImagePosition:icon?NSImageOnly:([b image]?NSImageLeft:NSNoImage)];
        [b setTitle:icon?@"":(shortBar?shortNames[i]:names[i])];
        if(icon||shortBar)sizes[i]=icon?37:56;
    }
    CGFloat x=10;
    for(int i=0;i<5;i++){
        if(i==2)x=width-10-sizes[2]-sizes[3]-sizes[4]-12;
        [items[i] setFrame:NSMakeRect(x,6,sizes[i],26)];x+=sizes[i]+6;
    }
    CGFloat left=NSMaxX([chat frame])+10,right=NSMinX([historyButton frame])-10;
    [folder setHidden:right-left<64];
    [folder setFrame:NSMakeRect(left,6,MAX(1,right-left),26)];
}
-(void)setFrameSize:(NSSize)size{[super setFrameSize:size];if(project)[self arrange];}
-(id)initWithHost:(NSWindow*)host{
    NSRect r=[[host contentView]bounds];r.origin.y=NSMaxY(r)-TA_BAR_HEIGHT;r.size.height=TA_BAR_HEIGHT;
    if((self=[super initWithFrame:r])){
        [self setAutoresizingMask:NSViewWidthSizable|NSViewMinYMargin];
        id app=[NSApp delegate];
        project=[self control:@"Проект…" icon:@"NSFolder" target:app action:@selector(openTurboAgent:) hint:@"Открыть папку проекта  ⌘O"];
        chat=[self control:@"Новый диалог" icon:@"NSAddTemplate" target:app action:@selector(newTab:) hint:@"Создать диалог в текущем проекте  ⌘T"];
        historyButton=[self control:@"История" icon:@"NSHistoryTemplate" target:host action:@selector(taHistory:) hint:@"Продолжить сохранённый диалог проекта"];
        tools=[self control:@"Инструменты" icon:@"NSInfo" target:host action:@selector(taTools:) hint:@"Инструменты агента и команды"];
        settings=[self control:@"Настройки" icon:@"NSActionTemplate" target:app action:@selector(preferences:) hint:@"Настройки  ⌘,"];
        folder=[self control:@"" icon:@"NSFolder" target:host action:@selector(taReveal:) hint:@""];
        [folder setBordered:NO];[[folder cell]setLineBreakMode:NSLineBreakByTruncatingMiddle];
        [self arrange];
    }
    return self;
}
-(void)setProjectPath:(NSString*)path{
    BOOL available=[path length]>0;
    [historyButton setEnabled:available];[folder setEnabled:available];
    [folder setTitle:available?[path stringByAbbreviatingWithTildeInPath]:@""];
    [folder setImagePosition:NSNoImage];
    [folder setToolTip:available?[NSString stringWithFormat:@"Показать в Finder\n%@",path]:nil];
}
@end

/* Only show files the CLI can resume. Open once, reject links and non-regular
   files, and bound the read even if the session changes while being listed. */
static NSDictionary *taSessionInfo(NSString *file,NSString *name,NSString *cwd){
    int f=open([file fileSystemRepresentation],O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(f<0)return nil;
    struct stat st;
    if(fstat(f,&st)||!S_ISREG(st.st_mode)||st.st_nlink!=1||st.st_uid!=getuid()||
       (st.st_mode&077)||st.st_size<=0||st.st_size>4*1024*1024){close(f);return nil;}
    size_t n=(size_t)st.st_size;
    FILE *stream=fdopen(f,"r");
    if(!stream){close(f);return nil;}
    char *bytes=malloc(n+1);cJSON *doc=NULL;
    if(bytes&&fread(bytes,1,n,stream)==n){
        bytes[n]=0;doc=cJSON_ParseWithOpts(bytes,NULL,1);
    }
    free(bytes);fclose(stream);
    NSDictionary *entry=nil;
    const char *path=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(doc,"cwd"));
    cJSON *messages=cJSON_GetObjectItemCaseSensitive(doc,"messages");
    if(path&&!strcmp(path,[cwd fileSystemRepresentation])&&cJSON_IsArray(messages)){
        cJSON *first=cJSON_GetArrayItem(messages,0);
        const char *content=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(first,"content"));
        NSString *topic=content?[NSString stringWithUTF8String:content]:nil;
        if(![topic length])topic=@"Диалог";
        if([topic length]>48)topic=[[topic substringWithRange:[topic rangeOfComposedCharacterSequencesForRange:NSMakeRange(0,47)]]stringByAppendingString:@"…"];
        topic=[[topic componentsSeparatedByCharactersInSet:[NSCharacterSet controlCharacterSet]]componentsJoinedByString:@" "];
        entry=[NSDictionary dictionaryWithObjectsAndKeys:name,@"id",topic,@"topic",[NSDate dateWithTimeIntervalSince1970:st.st_mtime],@"date",nil];
    }
    cJSON_Delete(doc);
    return entry;
}
static NSArray *taSessionList(NSString *projectPath){
    const char *home=getenv("HOME");
    if(!home||*home!='/')return nil;
    NSString *folder=[[NSString stringWithUTF8String:home]stringByAppendingPathComponent:@".turboagent"];
    struct stat st;
    if(lstat([folder fileSystemRepresentation],&st)||!S_ISDIR(st.st_mode)||st.st_uid!=getuid()||(st.st_mode&077))return nil;
    NSMutableArray *rows=[NSMutableArray array];
    NSString *cwd=[projectPath stringByResolvingSymlinksInPath];
    NSCharacterSet *invalid=[[NSCharacterSet characterSetWithCharactersInString:@"0123456789-"] invertedSet];
    for(NSString *file in [[NSFileManager defaultManager]contentsOfDirectoryAtPath:folder error:NULL]){
        if(![file hasSuffix:@".json"])continue;
        NSString *name=[file stringByDeletingPathExtension];
        if(![name length]||[name length]>=80||[name hasPrefix:@"-"]||[name rangeOfCharacterFromSet:invalid].location!=NSNotFound)continue;
        NSAutoreleasePool *pool=[NSAutoreleasePool new];
        NSDictionary *row=taSessionInfo([folder stringByAppendingPathComponent:file],name,cwd);
        if(row)[rows addObject:row];
        [pool drain];
    }
    [rows sortUsingDescriptors:[NSArray arrayWithObject:[[[NSSortDescriptor alloc]initWithKey:@"date" ascending:NO]autorelease]]];
    return rows;
}
