// Board-specific fallback for a cellular DSP call without a complete built-in pair.
static NSDictionary *(*socOriginalRoutes)(id,SEL);
static void (*socOriginalPick)(id,SEL,id);
static id (*socEnable)(id,SEL), (*socDisable)(id,SEL), (*socPicked)(id,SEL);
static NSString *const socHandset=@"org.unixnu.socrates.receiver";
static NSString *const socSpeaker=@"org.unixnu.socrates.speaker";
static uint64_t socReadCall(uint32_t action) {
    CFMutableDictionaryRef m=IOServiceMatching("AppleARMBacklight");
    mach_port_t p=m?IOServiceGetMatchingService(0,m):0;
    if(!p)return 0;
    NSData *word=CFBridgingRelease(IORegistryEntryCreateCFProperty(p,CFSTR("SocVoiceRoute"),NULL,0));
    NSData *raw=CFBridgingRelease(IORegistryEntryCreateCFProperty(p,CFSTR("SocCallProximity"),NULL,0));
    uint64_t w=0;
    SocCallSample f={0};
    if([raw isKindOfClass:NSData.class] && raw.length==sizeof f &&
       [word isKindOfClass:NSData.class] && word.length==sizeof w){
        [raw getBytes:&f length:sizeof f];
        [word getBytes:&w length:sizeof w];
    }
    if(f.stage!=10 || socRotationNow()-f.stamp>650 || !(w>>32))w=0;
    // Status comes from the DSP. The low word in SocVoiceRoute is only a request.
    if(w)w=(w&0xffffffff00000000ull)|(f.speaker?2:1);
    static uint64_t logged;
    if(__atomic_exchange_n(&logged,w,__ATOMIC_RELAXED)!=w)
        NSLog(@"[SocRoute] session=%u actual=%u",(unsigned)(w>>32),(unsigned)w);
    if(w && action){
        uint64_t next=(w&0xffffffff00000000ull)|action;
        NSNumber *n=@(next);
        kern_return_t rc=IORegistryEntrySetCFProperty(p,CFSTR("SocVoiceRoute"),(__bridge CFTypeRef)n);
        NSLog(@"[SocRoute] request=%u rc=%d",action,rc);
        if(rc)w=0;
    }
    IOObjectRelease(p);
    return w;
}
@interface NSObject (SocCallRouteInit)
- (instancetype)initWithUniqueIdentifier:(NSString *)uid name:(NSString *)name;
@end
static id socLocalRoute(BOOL loud,BOOL picked){
    Class cls=objc_getClass("TURoute");
    if(![cls instancesRespondToSelector:@selector(initWithUniqueIdentifier:name:)])return nil;
    BOOL zh=[NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
    id r=[[cls alloc] initWithUniqueIdentifier:loud?socSpeaker:socHandset name:loud?(zh?@"扬声器":@"Speaker"):@"iPhone"];
    const char *keys[]={"setReceiver:","setSpeaker:","setCurrentlyPicked:","setDefaultRoute:"};
    BOOL values[]={!loud,loud,picked,!loud};
    for(int i=0;i<4;i++){
        SEL s=sel_registerName(keys[i]);
        NSMethodSignature *sig=[r methodSignatureForSelector:s];
        if(sig.numberOfArguments!=3 || *sig.methodReturnType!='v' || !strchr("Bc",*[sig getArgumentTypeAtIndex:2]))return nil;
        ((void(*)(id,SEL,BOOL))objc_msgSend)(r,s,values[i]);
    }
    return r;
}
static BOOL socExternal(id route) {
    if(!route)return NO;
    const char *flags[]={"isBluetooth","isBluetoothLE","isWirelessHeadset","isWiredHeadset",
        "isWiredHeadphones","isCarAudio","isAirTunes","isCarKitRoute","isA2DPRoute","isAuxiliary","isHomePodFamily"};
    for(unsigned i=0;i<sizeof(flags)/sizeof(*flags);++i)
        if(socBoolQuery(route,flags[i],NO))return YES;
    return NO;
}
static BOOL socNeedsPair(NSDictionary *routes){
    if(!routes)return YES;
    if(![routes isKindOfClass:NSDictionary.class])return NO;
    BOOL rx=NO,sp=NO;
    for(id r in routes.allValues){
        if(socExternal(r))return NO;
        if(socBoolQuery(r,"isDisabled",NO))continue;
        BOOL a=socBoolQuery(r,"isReceiver",NO),b=socBoolQuery(r,"isSpeaker",NO);
        if(!a && !b && socBoolQuery(r,"isCurrentlyPicked",NO))return NO;
        rx|=a;sp|=b;
    }
    return !(rx && sp);
}
static uint64_t socLocalState(id self){
    uint64_t w=socReadCall(0);
    if(!w)return 0;
    NSDictionary *d=socOriginalRoutes(self,sel_registerName("routesByUniqueIdentifier"));
    return socNeedsPair(d)?w:0;
}
static NSDictionary *socCallRoutes(id self,SEL cmd){
    NSDictionary *original=socOriginalRoutes(self,cmd);
    @try{
        if(!socNeedsPair(original))return original;
        uint64_t w=socReadCall(0);
        if(!w)return original;
        BOOL loud=(uint32_t)w==2;
        id a=socLocalRoute(NO,!loud),b=socLocalRoute(YES,loud);
        if(a && b)return @{socHandset:a,socSpeaker:b};
    }@catch(NSException *unused){NSLog(@"[SocRoute] error=1");}
    return original;
}
static id socTarget(id self,SEL cmd){
    BOOL status=cmd==sel_registerName("pickedRoute");
    BOOL loud=cmd==sel_registerName("routeForSpeakerEnable");
    @try{
        uint64_t w=socLocalState(self);
        if(!status)NSLog(@"[SocRoute] target=%u ready=%u",loud?2:1,w!=0);
        if(w){
            BOOL actual=(uint32_t)w==2;
            id r=socLocalRoute(status?actual:loud,status || loud==actual);
            if(r)return r;
        }
    }@catch(NSException *unused){NSLog(@"[SocRoute] error=2");}
    return (status?socPicked:(loud?socEnable:socDisable))(self,cmd);
}
static void socRefreshRoutes(id controller){
    id q=getObj(controller,"queue");
    if(!q)return;
    dispatch_async((dispatch_queue_t)q,^{
        @try{
            id delegates=getObj(controller,"delegates");
            SEL notify=sel_registerName("routesChangedForRouteController:");
            for(id d in getObj(delegates,"allObjects"))
                if([d respondsToSelector:notify])((void(*)(id,SEL,id))objc_msgSend)(d,notify,controller);
        }@catch(NSException *unused){}
    });
}
static void socCallPick(id self,SEL cmd,id route){
    id uid=getObj(route,"uniqueIdentifier");
    uint32_t request=[socSpeaker isEqual:uid]?2:([socHandset isEqual:uid]?1:0);
    if(!request){socOriginalPick(self,cmd,route);return;}
    @try{
        if(socLocalState(self) && socReadCall(request))
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,220*NSEC_PER_MSEC),dispatch_get_main_queue(),^{socRefreshRoutes(self);});
    }@catch(NSException *unused){NSLog(@"[SocRoute] error=3");}
}
static void socCallSetup(void){
    static BOOL installed;
    if(installed)return;
    Class cls=objc_getClass("TURouteController");
    // InCallService 24A446 adds the first two selectors via its UI category.
    const char *names[]={"routeForSpeakerEnable","routeForSpeakerDisable","pickedRoute","routesByUniqueIdentifier","pickRoute:"};
    IMP replacements[]={(IMP)socTarget,(IMP)socTarget,(IMP)socTarget,(IMP)socCallRoutes,(IMP)socCallPick};
    IMP *originals[]={(IMP*)&socEnable,(IMP*)&socDisable,(IMP*)&socPicked,(IMP*)&socOriginalRoutes,(IMP*)&socOriginalPick};
    Method methods[5];
    for(int i=0;i<5;i++){
        Method m=class_getInstanceMethod(cls,sel_registerName(names[i]));
        char ret[16]={},arg[16]={};
        if(m){method_getReturnType(m,ret,sizeof ret);if(i==4)method_getArgumentType(m,2,arg,sizeof arg);}
        if(!m || method_getNumberOfArguments(m)!=(i==4?3u:2u) ||
           (i==4?(ret[0]!='v'||arg[0]!='@'):ret[0]!='@')){
            NSLog(@"[SocRoute] classOK=%d gate=%d",cls!=Nil,i+1);return;
        }
        methods[i]=m;
        *originals[i]=method_getImplementation(m);
    }
    for(int i=4;i>=0;i--)method_setImplementation(methods[i],replacements[i]);
    installed=YES;
    NSLog(@"[SocRoute] installed=1");
    static dispatch_source_t timer;
    timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
    dispatch_source_set_timer(timer,DISPATCH_TIME_NOW,300*NSEC_PER_MSEC,50*NSEC_PER_MSEC);
    dispatch_source_set_event_handler(timer,^{
        static uint64_t previous;
        uint64_t w=socReadCall(0);
        if(previous==w)return;
        previous=w;
        NSLog(@"[SocRoute] session=%u selected=%u",(unsigned)(w>>32),(unsigned)w);
        id center=getObj(objc_getClass("TUCallCenter"),"sharedInstance");
        socRefreshRoutes(getObj(center,"routeController"));
    });
    dispatch_resume(timer);
}
