// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Proximity.h"
typedef struct {uint32_t stamp,off,n,near,valid; int32_t stage,speaker;} SocCallSample;
static BOOL socProximitySet(id m,BOOL near) {
    SEL sel=sel_registerName("_setObjectInProximity:detectionMode:");
    if(![m respondsToSelector:sel])return NO;
    NSMethodSignature *sig=[m methodSignatureForSelector:sel];
    if(sig.numberOfArguments!=4 || *sig.methodReturnType!='v' ||
       !strchr("Bc",[sig getArgumentTypeAtIndex:2][0]))return NO;
    char type=[sig getArgumentTypeAtIndex:3][0];
    if(strchr("qQ",type))((void(*)(id,SEL,BOOL,NSUInteger))objc_msgSend)(m,sel,near,0);
    else if(strchr("iI",type))((void(*)(id,SEL,BOOL,unsigned))objc_msgSend)(m,sel,near,0);
    else return NO;
    return YES;
}
static void socProxClient(id target) {
    static __weak id registered;
    SEL sel=sel_registerName("client:wantsProximityDetectionEnabled:");
    id old=registered;
    if(old==target)return;
    NSString *key=@"org.unixnu.socrates.handset";
    if(old) ((void(*)(id,SEL,id,BOOL))objc_msgSend)(old,sel,key,NO);
    registered=nil;
    if(![target respondsToSelector:sel])return;
    NSMethodSignature *sig=[target methodSignatureForSelector:sel];
    if(sig.numberOfArguments!=4 || *sig.methodReturnType!='v' ||
       *[sig getArgumentTypeAtIndex:2]!='@' || !strchr("Bc",*[sig getArgumentTypeAtIndex:3]))return;
    ((void(*)(id,SEL,id,BOOL))objc_msgSend)(target,sel,key,YES);
    registered=target;
}
static void socProximityUpdate(SocCallSample f,BOOL active) {
    static SocNearFilter filter;
    static __weak id owner;
    static unsigned previous=~0u;
    id held=owner;
    @try {
        id center=active?getObj(objc_getClass("TUCallCenter"),"sharedInstance"):nil;
        id call=getObj(center,"frontmostCall");
        id route=getObj(getObj(center,"routeController"),"pickedRoute");
        BOOL voice=socBoolQuery(call,"isConnected",NO) && !socBoolQuery(call,"isOnHold",YES) && !socBoolQuery(call,"isVideo",YES);
        BOOL native=socBoolQuery(route,"isReceiver",NO);
        BOOL spk=socBoolQuery(route,"isSpeaker",NO);
        BOOL external=NO;
        const char *const other[]={"isBluetooth","isBluetoothLE","isWirelessHeadset","isWiredHeadset",
            "isWiredHeadphones","isCarAudio","isAirTunes","isCarKitRoute","isA2DPRoute","isAuxiliary","isHomePodFamily"};
        for(unsigned i=0;route && i<sizeof(other)/sizeof(*other);i++)
            if(socBoolQuery(route,other[i],NO)){external=YES;break;}
        BOOL rx=socReceiver(native,external,spk,f.stage,f.speaker);
        id m=nil;
        if(active) {
            id app=getObj(objc_getClass("UIApplication"),"sharedApplication");
            for(id scene in getObj(app,"connectedScenes"))
                if(socBoolQuery(scene,"isMainDisplayWindowScene",NO)){m=getObj(scene,"proximitySensorManager");break;}
        }

        BOOL permitted=socBoolQuery(m,"isProximityDetectionPermitted",NO);
        if(voice && rx && permitted && (!f.off || held) && socRotationNow()-f.stamp<=650u)socProxClient(m);
        BOOL enabled=socBoolQuery(m,"isProximityDetectionEnabled",NO);
        BOOL want=socNearDecision(&filter,socRotationNow(),f.stamp,active && f.valid==1,f.near,
            voice && rx && permitted && (!held || held==m),f.off,held!=nil);
        if(held && !want) {
            if(socProximitySet(held,NO))owner=nil;
        } else if(!held && want && !socBoolQuery(m,"isObjectInProximity",YES)) {
            if(socProximitySet(m,YES))owner=m;
        }
        BOOL use=voice && rx && permitted && socRotationNow()-f.stamp<=650u && (!f.off || owner!=nil);
        if(!use)socProxClient(nil);
        unsigned flags=(native<<10)|(external<<11)|(spk<<12)|((route!=nil)<<13)|((f.stage==10)<<14)|((f.speaker==1)<<15)|active|voice<<1|rx<<2|enabled<<3|permitted<<4|f.valid<<5|f.near<<6|f.off<<7|want<<8|(owner!=nil)<<9;
        if(flags!=previous) {
            NSLog(@"[SocProx] call=%d voice=%d receiver=%d enabled=%d permitted=%d valid=%u near=%u off=%u want=%d owned=%d",active,voice,rx,enabled,permitted,f.valid,f.near,f.off,want,owner!=nil);
            NSLog(@"[SocProx] route=%d native=%d external=%d speaker=%d stage=%d dspSpeaker=%d object=%d",route!=nil,native,external,spk,f.stage,f.speaker,socBoolQuery(m,"isObjectInProximity",NO));
            previous=flags;
        }
    } @catch(NSException *ex) {
        filter.pending=0;
        @try { if(held && socProximitySet(held,NO))owner=nil; } @catch(NSException *ignored) {}
        @try {socProxClient(nil);} @catch(NSException *ignored) {}
        NSLog(@"[SocProx] %@",ex.name);
    }
}
static BOOL socProxPoll(mach_port_t port) {
    static unsigned tail,serial;
    NSData *v=port?CFBridgingRelease(IORegistryEntryCreateCFProperty(port,CFSTR("SocCallProximity"),NULL,0)):nil;
    SocCallSample f={0};
    BOOL active=[v isKindOfClass:NSData.class] && v.length==sizeof f;
    if(active){[v getBytes:&f length:sizeof f];tail=5;}
    else if(tail)tail--;
    else return NO;
    unsigned ticket=__atomic_add_fetch(&serial,1,__ATOMIC_RELEASE);
    dispatch_async(dispatch_get_main_queue(),^{
        if(ticket==__atomic_load_n(&serial,__ATOMIC_ACQUIRE))socProximityUpdate(f,active);
    });
    return YES;
}
