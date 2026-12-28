// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Rotation.h"
static unsigned socRotationSerial;
static uint32_t socRotationNow(void) {
    static mach_timebase_info_data_t scale;
    if(!scale.denom) mach_timebase_info(&scale);
    return (uint32_t)(((__uint128_t)mach_absolute_time()*scale.numer)/scale.denom/1000000);
}
static BOOL socBoolQuery(id obj,const char *name,BOOL fallback) {
    SEL sel=sel_registerName(name);
    if(![obj respondsToSelector:sel])return fallback;
    return ((BOOL(*)(id,SEL))objc_msgSend)(obj,sel);
}
static id socEmbeddedPipeline(void) {
    id app=getObj(objc_getClass("UIApplication"),"sharedApplication");
    Class target=objc_getClass("SBTraitsEmbeddedDisplayPipelineManager");
    for(id scene in getObj(app,"connectedScenes")) {
        if(!socBoolQuery(scene,"isMainDisplayWindowScene",NO)) continue;
        id pipeline=getObj(scene,"traitsPipelineManager");
        if(target && [pipeline isKindOfClass:target]) return pipeline;
    }
    return nil;
}
static void socOrientationNotify(unsigned pose) {
    static __weak id lastManager;
    static unsigned sent, failures;
    static BOOL disabled;
    if(disabled)return;
    if(!pose){sent=0; lastManager=nil;return;}
    @try {
        id lock=getObj(objc_getClass("SBOrientationLockManager"),"sharedInstance");
        if(socBoolQuery(lock,"isUserLocked",YES)) {
            if(sent!=9)NSLog(@"[SocRotate] orientation locked or unavailable");
            sent=9;return;
        }
        id manager=socEmbeddedPipeline();
        if(!manager) {
            if(!(failures++%40)) NSLog(@"[SocRotate] waiting for embedded pipeline");
            return;
        }
        if(sent==pose && manager==lastManager)return;
        SEL sel=sel_registerName("accelerometer:didChangeDeviceOrientation:");
        NSMethodSignature *sig=[manager methodSignatureForSelector:sel];
        if(!sig || sig.numberOfArguments!=4 || sig.methodReturnType[0]!='v' ||
           [sig getArgumentTypeAtIndex:2][0]!='@' ||
           !strchr("qiQI",[sig getArgumentTypeAtIndex:3][0])) {
            disabled=YES; NSLog(@"[SocRotate] unexpected orientation callback signature"); return;
        }
        id sender=nil;
        Ivar iv=class_getInstanceVariable([manager class],"_accelerometer");
        if(iv && ivar_getTypeEncoding(iv) && ivar_getTypeEncoding(iv)[0]=='@')sender=object_getIvar(manager,iv);
        char type=[sig getArgumentTypeAtIndex:3][0];
        if(type=='i'||type=='I') ((void(*)(id,SEL,id,int))objc_msgSend)(manager,sel,sender,(int)pose);
        else ((void(*)(id,SEL,id,NSInteger))objc_msgSend)(manager,sel,sender,(NSInteger)pose);
        sent=pose;lastManager=manager;
        NSLog(@"[SocRotate] device=%u sender=%d",pose,sender!=nil);
    } @catch(NSException *exc) {
        disabled=YES;
        NSLog(@"[SocRotate] stopped %@",exc.name);
    }
}
#include "Proximity.inc"
#include "Lift.inc"
static void socRotationStart(void) {
    static dispatch_source_t timer;
    if(timer)return;
    dispatch_queue_t q=dispatch_queue_create("org.unixnu.socrates.rotation",DISPATCH_QUEUE_SERIAL);
    socLiftSubscribe();
    dispatch_async(q,^{socLiftObserve(q);});
    for(int i=2;i<=32;i*=4)dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)i*NSEC_PER_SEC),dispatch_get_main_queue(),^{socLiftSync();dispatch_async(q,^{socLiftObserve(q);});});
    [[NSNotificationCenter defaultCenter] addObserverForName:NSUserDefaultsDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(__unused NSNotification *n){socLiftSync();}];
    timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,q);
    if(!timer)return;
    dispatch_source_set_timer(timer,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC),125*NSEC_PER_MSEC,20*NSEC_PER_MSEC);
    dispatch_source_set_event_handler(timer,^{
        @autoreleasepool {
            static mach_port_t port;
            static unsigned prev=99, miss=0;
            static SocPose filter;
            static uint32_t last;
            uint32_t now=socRotationNow();
            static BOOL inCall;
            if(miss>=4 && !inCall && now-last<350u)return;
            last=now;
            if(!port) {
                CFMutableDictionaryRef m=IOServiceMatching("AppleARMBacklight");
                if(m)port=IOServiceGetMatchingService(0,m);
            }
            inCall=socProxPoll(port);
            id value=port?CFBridgingRelease(IORegistryEntryCreateCFProperty(port,CFSTR("SocAccelerometer"),NULL,0)):nil;
            uint32_t frame[7];
            BOOL ok=[value isKindOfClass:NSData.class] && [value length]==sizeof frame;
            if(!ok && !inCall)socLiftPoll(port);
            if(ok) { [value getBytes:frame length:sizeof frame];miss=0; }
            else if(++miss==4 && !inCall && port) { IOObjectRelease(port); port=0; }
            unsigned pose=socPosePush(&filter,ok?frame:NULL,socRotationNow());
            if(prev!=pose) {
                NSLog(@"[SocRotate] pose=%u available=%d",pose,ok);
                prev=pose;
            }
            if(!pose && !ok && miss>1)return;
            if(__atomic_exchange_n(&socRotationSerial,1,__ATOMIC_ACQ_REL))return;
            dispatch_async(dispatch_get_main_queue(),^{
                __atomic_store_n(&socRotationSerial,0,__ATOMIC_RELEASE);
                if(!pose || socRotationNow()-now<450u)socOrientationNotify(pose);
            });
        }
    });
    dispatch_resume(timer);
    NSLog(@"[SocRotate] E16JQ start");
}
