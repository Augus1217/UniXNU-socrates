// SPDX-License-Identifier: BSD-2-Clause-Patent
static uint32_t socLiftRead(mach_port_t port) {
    NSData *data=port?CFBridgingRelease(IORegistryEntryCreateCFProperty(port,CFSTR("SocLift"),NULL,0)):nil;
    uint32_t t=0;
    if([data isKindOfClass:NSData.class] && data.length==sizeof t)[data getBytes:&t length:sizeof t];
    return t;
}
static void socLiftPoll(mach_port_t port) {
    static uint32_t previous;
    uint32_t stamp=socLiftRead(port);
    if(!stamp || stamp==previous)return;
    previous=stamp;
    NSLog(@"[SocLift] detected %u delivery_ms=%u",stamp,socRotationNow()-stamp);
    dispatch_async(dispatch_get_main_queue(),^{
        @try {
            if(socRotationNow()-stamp>1450u)return;
            id lock=getObj(objc_getClass("SBLockScreenManager"),"sharedInstanceForMainDisplay");
            id manager=getObj(lock,"_liftToWakeManager");
            id controller=getObj(manager,"_liftToWakeController");
            id defaults=getObj(controller,"_idleTimerDefaults");
            BOOL enabled=socBoolQuery(defaults,"supportLiftToWake",
                [[NSUserDefaults standardUserDefaults] objectForKey:@"SBSupportLiftToWake"] ?
                [[NSUserDefaults standardUserDefaults] boolForKey:@"SBSupportLiftToWake"] : YES);
            NSLog(@"[SocLift] defaults=%d enabled=%d",defaults!=nil,enabled);
            if(!enabled)return;
            id center=getObj(objc_getClass("TUCallCenter"),"sharedInstance");
            BOOL on=socBoolQuery(lock,"isScreenOn",YES);
            BOOL call=getObj(center,"frontmostCall")!=nil;
            SEL tap=sel_registerName("_wakeScreenForTapToWake");
            NSMethodSignature *sig=[lock methodSignatureForSelector:tap];
            BOOL supported=sig.numberOfArguments==2 && *sig.methodReturnType=='v';
            NSLog(@"[SocLift] lock=%d on=%d call=%d supported=%d",lock!=nil,on,call,supported);
            if(on || call || !supported)return;
            // Ask SpringBoard to wake the lock screen. Never program the panel or unlock.
            ((void(*)(id,SEL))objc_msgSend)(lock,tap);
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,500*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
                NSLog(@"[SocLift] screen after request=%d",socBoolQuery(lock,"isScreenOn",NO));
            });
        } @catch(NSException *ex){NSLog(@"[SocLift] %@",ex.name);}
    });
}
// SpringBoard only. Use the rotation queue so fallback and callback share deduplication.
extern void *IONotificationPortCreate(mach_port_t);
extern void IONotificationPortSetDispatchQueue(void *,dispatch_queue_t);
extern void IONotificationPortDestroy(void *);
extern kern_return_t IOServiceAddInterestNotification(void *,mach_port_t,const char *,
    void (*)(void *,mach_port_t,uint32_t,void *),void *,mach_port_t *);
static void socLiftInterest(__unused void *ctx,mach_port_t service,uint32_t type,__unused void *arg) {
    @autoreleasepool {
        if(type==0xe0000130u) socLiftPoll(service);
    }
}
static void socLiftObserve(dispatch_queue_t queue){
    static void *notifications;
    static mach_port_t token,service;
    if(notifications)return;
    CFMutableDictionaryRef match=IOServiceMatching("AppleARMBacklight");
    if(!match)return;
    service=IOServiceGetMatchingService(0,match);
    if(!service)return;
    notifications=IONotificationPortCreate(0);
    if(!notifications){IOObjectRelease(service);return;}
    IONotificationPortSetDispatchQueue(notifications,queue);
    kern_return_t rc=IOServiceAddInterestNotification(notifications,service,"IOGeneralInterest",socLiftInterest,NULL,&token);
    NSLog(@"[SocLift] subscribe=%x",rc);
    if(rc){IONotificationPortDestroy(notifications);notifications=NULL;IOObjectRelease(service);}
}
static void socLiftSync(void){
    @try {
        id lock=getObj(objc_getClass("SBLockScreenManager"),"sharedInstanceForMainDisplay");
        id defaults=getObj(getObj(getObj(lock,"_liftToWakeManager"),"_liftToWakeController"),"_idleTimerDefaults");
        id stored=[[NSUserDefaults standardUserDefaults] objectForKey:@"SBSupportLiftToWake"];
        if(!defaults && !stored)return;
        BOOL enabled=socBoolQuery(defaults,"supportLiftToWake",stored?[stored boolValue]:YES);
        static int last=-1;
        if(last==enabled)return;
        CFMutableDictionaryRef m=IOServiceMatching("AppleARMBacklight");
        mach_port_t p=m?IOServiceGetMatchingService(0,m):0;
        if(!p)return;
        NSNumber *v=@(enabled?1:0);
        kern_return_t rc=IORegistryEntrySetCFProperty(p,CFSTR("SocLiftEnabled"),(__bridge CFTypeRef)v);
        IOObjectRelease(p);
        NSLog(@"[SocLift] preference=%d sync=%x",enabled,rc);
        if(!rc)last=enabled;
    } @catch(NSException *ex){NSLog(@"[SocLift] sync %@",ex.name);}
}
