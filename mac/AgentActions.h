-(NSString*)taProject{
    Terminal *t=[self active];
    NSString *path=t?[t->session objectForKey:@"Directory"]:nil;
    return [path length]?path:nil;
}
-(void)taReveal:(id)sender{
    NSString *folder=[self taProject];
    if(folder)[[NSWorkspace sharedWorkspace]selectFile:nil inFileViewerRootedAtPath:folder];
}
-(void)taHistory:(id)sender{
    NSString *path=[[[self taProject]copy]autorelease];
    if(!path)return;
    NSArray *rows=taSessionList(path);
    if(![rows count]){
        NSRunAlertPanel(@"История пока пуста",@"Здесь появятся диалоги этой папки после первого ответа агента.",@"ОК",nil,nil);
        return;
    }
    NSAlert *a=[[[NSAlert alloc]init]autorelease];
    [a setMessageText:@"История проекта"];
    [a setInformativeText:@"Диалог продолжится в новой вкладке. Исходная история сохранится отдельно."];
    NSPopUpButton *picker=[[[NSPopUpButton alloc]initWithFrame:NSMakeRect(0,0,456,26) pullsDown:NO]autorelease];
    NSDateFormatter *fmt=[[[NSDateFormatter alloc]init]autorelease];
    [fmt setDateFormat:@"dd.MM.yyyy  HH:mm"];
    for(NSDictionary *row in rows){
        NSString *label=[NSString stringWithFormat:@"%@   ·   %@",[fmt stringFromDate:[row objectForKey:@"date"]],[row objectForKey:@"topic"]];
        NSMenuItem *item=[[[NSMenuItem alloc]initWithTitle:label action:NULL keyEquivalent:@""]autorelease];
        [item setRepresentedObject:[row objectForKey:@"id"]];
        [[picker menu]addItem:item];
    }
    [picker selectItemAtIndex:0];[a setAccessoryView:picker];[a addButtonWithTitle:@"Продолжить"];[a addButtonWithTitle:@"Отмена"];
    if([a runModal]!=NSAlertFirstButtonReturn||![self isVisible])return;
    directory=path;agentResumeID=[[picker selectedItem]representedObject];
    [self addSession:NO];
}
-(void)taTools:(id)sender{
    NSAlert *a=[[[NSAlert alloc]init]autorelease];
    [a setMessageText:@"Инструменты агента"];
    [a setInformativeText:@"Опишите задачу в диалоге. Агент выберет инструменты. Перед запуском команд и записью файлов проверьте запрос на подтверждение."];
    NSArray *lines=[NSArray arrayWithObjects:
        @"Файлы проекта",@"list   read   grep   write   edit",
        @"Команды и приложения",@"bash   applescript",
        @"Буфер обмена",@"clipboard_read   clipboard_write",
        @"Память проекта",@"remember   /memory",
        @"Сведения о Mac",@"/system",
        @"Ключ DeepSeek",@"/key   (только в строке диалога)",
        @"Справка",@"/help   /tools   /usage",nil];
    NSView *grid=[[[NSView alloc]initWithFrame:NSMakeRect(0,0,456,168)]autorelease];
    for(int i=0;i<[lines count];i++){
        BOOL value=i%2;
        NSTextField *f=[[[NSTextField alloc]initWithFrame:NSMakeRect(value?171:0,145-(i/2)*23,value?285:169,19)]autorelease];
        [f setBordered:NO];[f setEditable:NO];[f setSelectable:value];[f setDrawsBackground:NO];
        [f setFont:value?[NSFont userFixedPitchFontOfSize:12]:[NSFont boldSystemFontOfSize:12]];
        [f setStringValue:[lines objectAtIndex:i]];[grid addSubview:f];
    }
    [a setAccessoryView:grid];[a addButtonWithTitle:@"Готово"];[a runModal];
}
