// SPDX-License-Identifier: BSD-2-Clause-Patent
// Preferences, iOS 27 24A446. Display & Brightness owns the slider. The
// Auto-Brightness switch belongs to Accessibility > Display & Text Size.
static NSString *const socSwitchID=@"AUTO_BRIGHTNESS";
static id (*socNativeMode)(id,SEL,id);
static void (*socNativeSet)(id,SEL,id,id);
static void (*socAttached)(id,SEL);
static void (*socAXAppeared)(id,SEL,BOOL);
static id (*socAXRows)(id,SEL);
static id (*socDBSValue)(id,SEL,id);
static void (*socCellRefresh)(id,SEL,id);
static void (*socDBSAppeared)(id,SEL,BOOL);
static BOOL socSliderInstalled,socAXInstalled;
static char socAXSourceKey;
static id socGetMode(id self,SEL cmd,id spec) {
    SocBrightness b;
    if(socDecode(socRead(),&b)) return @(b.enabled!=0);
    return socNativeMode(self,cmd,spec);
}
static id socSwitchIn(NSArray *rows);
static void socReloadSwitch(id list) {
    SEL reload=sel_registerName("reloadSpecifier:");
    if(!list || !getObj(getObj(list,"viewIfLoaded"),"window")) return;
    id spec=socSwitchIn(getObj(list,"specifiers"));
    if(spec && [list respondsToSelector:reload])
        ((void(*)(id,SEL,id))objc_msgSend)(list,reload,spec);
}
static void socSetMode(id self,SEL cmd,id value,id spec) {
    if(![value isKindOfClass:NSNumber.class]) return;
    SocBrightness b;
    if(!socDecode(socRead(),&b)) {socNativeSet(self,cmd,value,spec);return;}
    BOOL ok=socWriteAuto([value boolValue]);
    // Keep the system preference and the accessibility change notification.
    if(ok) socNativeSet(self,cmd,value,spec);
    __weak id owner=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(ok?300:1)*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        socReloadSwitch(owner);
    });
}
static NSString *socAXTitle(id list) {
    NSString *lang=[NSLocale preferredLanguages].firstObject;
    NSString *title=[lang hasPrefix:@"zh"]?@"自动亮度调节":@"Auto-Brightness";
    if([lang hasPrefix:@"zh-Hant"]) title=@"自動調整亮度";
    return [[NSBundle bundleForClass:[list class]] localizedStringForKey:socSwitchID
        value:title table:@"Accessibility"];
}
// The controller finalizes a mutable list with filterBuddy: and then caches
// an immutable copy. Install the entry before the copy whenever possible.
static void (*socFilterBuddy)(id,SEL,id);
static id socSwitchIn(NSArray *rows) {
    for(id row in rows)
        if([socSwitchID isEqual:getObj(row,"identifier")]) return row;
    return nil;
}
static BOOL socPrepareRows(id list,NSMutableArray *rows) {
    if(![rows isKindOfClass:NSMutableArray.class] || !rows.count) return NO;
    NSString *title=socAXTitle(list);
    id native=socSwitchIn(rows);
    if(!native) {
        for(id item in rows) if([title isEqual:getObj(item,"name")]) {native=item;break;}
    }
    SocBrightness b;
    if(!socDecode(socRead(),&b)) return NO;
    if(native) {
        SEL prop=sel_registerName("setProperty:forKey:");
        if([native respondsToSelector:prop])
            ((void(*)(id,SEL,id,id))objc_msgSend)(native,prop,@YES,@"enabled");
        return NO;
    }
    Class cls=objc_lookUpClass("PSSpecifier");
    SEL factory=sel_registerName("preferenceSpecifierNamed:target:set:get:detail:cell:edit:");
    if(![cls respondsToSelector:factory]) return NO;
    id group=getObj(cls,"emptyGroupSpecifier");
    id row=((id(*)(id,SEL,id,id,SEL,SEL,Class,NSInteger,Class))objc_msgSend)(
        cls,factory,title,list,sel_registerName("setAutoBrightnessEnabled:specifier:"),
        sel_registerName("autoBrightnessEnabled:"),Nil,6,Nil);
    SEL setID=sel_registerName("setIdentifier:");
    if(!group || ![row respondsToSelector:setID]) return NO;
    ((void(*)(id,SEL,id))objc_msgSend)(row,setID,socSwitchID);
    [rows addObject:group];[rows addObject:row];
    return YES;
}
static void socFinalizeAX(id list,SEL cmd,id rows) {
    socFilterBuddy(list,cmd,rows);
    if(socPrepareRows(list,rows)) NSLog(@"[SocratesUI] AX Auto-Brightness included before copy");
}
static id socAXSpecifiers(id list,SEL cmd) {
    NSArray *rows=socAXRows(list,cmd);
    if(![rows isKindOfClass:NSArray.class] || !rows.count ||
       rows==objc_getAssociatedObject(list,&socAXSourceKey)) return rows;
    // For a bundle loaded late, repair an existing cache only if this is
    // exactly the immutable list the controller just returned. Never call
    // reloadSpecifiers or add table rows from inside a data source callback.
    Ivar iv=class_getInstanceVariable(object_getClass(list),"_specifiers");
    if(!iv || ivar_getTypeEncoding(iv)[0]!='@' || object_getIvar(list,iv)!=rows) return rows;
    NSMutableArray *updated=[rows mutableCopy];
    if(socPrepareRows(list,updated) && object_getIvar(list,iv)==rows) {
        rows=[updated copy];
        object_setIvarWithStrongDefault(list,iv,rows);
        NSLog(@"[SocratesUI] AX Auto-Brightness restored to cache");
    }
    if(socSwitchIn(rows)) objc_setAssociatedObject(list,&socAXSourceKey,rows,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    return rows;
}
static void socAXAppear(id self,SEL cmd,BOOL animated) {
    socAXAppeared(self,cmd,animated);
    socReloadSwitch(self);
}
// The native value comes from the system slider, which does not see a
// panel-only ALS change. Supply the same value on the first load and on
// refresh as the control center mirror. Preserve all native setter behavior.
static id socBacklightValue(id self,SEL sel,id spec) {
    id value=socDBSValue(self,sel,spec);
    SocBrightness b;
    if(!socDecode(socRead(),&b) || !b.writes || b.blank || b.error) return value;
    return @(b.slider/65536.);
}
static void socBindCell(id cell) {
    if(!getObj(cell,"window")) return;
    id slider=socControl(cell);
    if(slider && !socBusy(slider)) socReflect(slider,socRead());
    socStartView(cell);
}
static void socRefreshCell(id self,SEL sel,id spec) {
    socCellRefresh(self,sel,spec);
    socBindCell(self);
}
static void socCellAttached(id self,SEL cmd) {
    socAttached(self,cmd);
    if(getObj(self,"window")) socBindCell(self);
    else objc_setAssociatedObject(self,&socActiveKey,nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
static void socDBSAppear(id list,SEL cmd,BOOL animated) {
    socDBSAppeared(list,cmd,animated);
    id table=getObj(list,"table")?:getObj(list,"tableView");
    for(id cell in getObj(table,"visibleCells")) if(socIsDisplayCell(cell)) socBindCell(cell);
}
static BOOL socInstallSettings(void) {
    // Each bundle is lazy and the user can enter either pane first.
    Class cell=objc_lookUpClass("DBSBrightnessSliderCell");
    Class dbs=objc_lookUpClass("DBSSettingsController");
    Class mgr=objc_lookUpClass("DBSBrightnessManager");
    if(mgr && !socDBSValue) hookClassMethodSafe(mgr,sel_registerName("backlightValue:"),(IMP)socBacklightValue,(IMP *)&socDBSValue);
    if(!socSliderInstalled && cell && dbs) {
        if(!socCellRefresh) hookClassMethodSafe(cell,sel_registerName("refreshCellContentsWithSpecifier:"),(IMP)socRefreshCell,(IMP *)&socCellRefresh);
        socSliderInstalled=hookClassMethodSafe(cell,sel_registerName("didMoveToWindow"),(IMP)socCellAttached,(IMP *)&socAttached);
        if(socSliderInstalled) hookClassMethodSafe(dbs,sel_registerName("viewDidAppear:"),(IMP)socDBSAppear,(IMP *)&socDBSAppeared);
        NSLog(@"[SocratesUI] Settings slider=%d",socSliderInstalled);
    }
    Class ax=objc_lookUpClass("AXDisplayController");
    SEL get=sel_registerName("autoBrightnessEnabled:"),set=sel_registerName("setAutoBrightnessEnabled:specifier:");
    if(!socAXInstalled && ax && objc_lookUpClass("PSSpecifier") &&
       class_getInstanceMethod(ax,get) && class_getInstanceMethod(ax,set)) {
        if(!socNativeMode) hookClassMethodSafe(ax,get,(IMP)socGetMode,(IMP *)&socNativeMode);
        if(!socNativeSet) hookClassMethodSafe(ax,set,(IMP)socSetMode,(IMP *)&socNativeSet);
        if(socNativeMode && socNativeSet) {
            SEL filter=sel_registerName("filterBuddy:");
            Method f=class_getInstanceMethod(ax,filter);
            char t[16]={0},param[16]={0};
            if(f && method_getNumberOfArguments(f)==3) {
                method_getReturnType(f,t,sizeof t);method_getArgumentType(f,2,param,sizeof param);
                if(t[0]=='v' && param[0]=='@' && !socFilterBuddy)
                    hookClassMethodSafe(ax,filter,(IMP)socFinalizeAX,(IMP *)&socFilterBuddy);
            }
            socAXInstalled=hookClassMethodSafe(ax,sel_registerName("specifiers"),(IMP)socAXSpecifiers,(IMP *)&socAXRows);
            if(socAXInstalled) hookClassMethodSafe(ax,sel_registerName("viewDidAppear:"),(IMP)socAXAppear,(IMP *)&socAXAppeared);
        }
        NSLog(@"[SocratesUI] Accessibility Auto-Brightness=%d",socAXInstalled);
    }
    return socAXInstalled && socSliderInstalled && socDBSValue!=NULL;
}
static void socSettingsStart(void) {
    NSNotificationCenter *nc=[NSNotificationCenter defaultCenter];
    // A settings bundle can load off the main thread. Retry on activation
    // even if no further NSBundleDidLoad notification is delivered.
    [nc addObserverForName:@"UIApplicationDidBecomeActiveNotification" object:nil queue:[NSOperationQueue mainQueue]
        usingBlock:^(__unused NSNotification *note) {socInstallSettings();}];
    if(socInstallSettings()) return;
    __block id observer=nil;
    observer=[nc addObserverForName:NSBundleDidLoadNotification object:nil queue:nil
        usingBlock:^(__unused NSNotification *n) {
            void (^install)(void)=^{
                if(observer && socInstallSettings()) {
                    [[NSNotificationCenter defaultCenter] removeObserver:observer];observer=nil;
                }
            };
            if([NSThread isMainThread]) install();
            else dispatch_async(dispatch_get_main_queue(),install);
        }];
    dispatch_async(dispatch_get_main_queue(),^{socInstallSettings();});
}
