// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../package/brightness/Brightness.h"
#ifndef SOC_UI_TEST
#import <mach/mach.h>
extern CFMutableDictionaryRef IOServiceMatching(const char *);
extern mach_port_t IOServiceGetMatchingService(mach_port_t, CFDictionaryRef);
extern CFTypeRef IORegistryEntryCreateCFProperty(mach_port_t,CFStringRef,CFAllocatorRef,uint32_t);
extern kern_return_t IOObjectRelease(mach_port_t);

extern kern_return_t IORegistryEntrySetCFProperty(mach_port_t,CFStringRef,CFTypeRef);
static BOOL socWriteAuto(BOOL on) {
    CFMutableDictionaryRef match=IOServiceMatching("AppleARMBacklight");
    if(!match) return NO;
    mach_port_t service=IOServiceGetMatchingService(MACH_PORT_NULL,match);
    if(!service) return NO;
    NSNumber *v=@((int)on);
    kern_return_t result=IORegistryEntrySetCFProperty(service,CFSTR("SocAutoBrightness"),(__bridge CFTypeRef)v);
    IOObjectRelease(service);
    NSLog(@"[SocratesUI] ALS mode %d result %x",on,(unsigned)result);
    return result==KERN_SUCCESS;
}
static NSData *socRead(void) {
    CFDictionaryRef match=IOServiceMatching("AppleARMBacklight");
    if (!match) return nil;
    mach_port_t service=IOServiceGetMatchingService(MACH_PORT_NULL,match);
    if (!service) return nil;
    id data=CFBridgingRelease(IORegistryEntryCreateCFProperty(service,CFSTR("SocratesBrightness"),NULL,0));
    IOObjectRelease(service);
    return [data isKindOfClass:[NSData class]] ? data : nil;
}
#endif
static BOOL socDecode(NSData *data,SocBrightness *out) {
    if (data.length!=sizeof *out) return NO;
    [data getBytes:out length:sizeof *out];
    return out->magic==SOC_BL_MAGIC && out->level>=8 && out->level<=2047 &&
           out->enabled<=1 && out->slider==socSlider(out->level);
}
static void socReadAsync(void (^callback)(NSData *)) {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0), ^{
        @autoreleasepool {
            NSData *data=socRead();
            dispatch_async(dispatch_get_main_queue(), ^{callback(data);});
        }
    });
}
static BOOL socBusy(id v) {
    for (NSString *key in @[@"isTracking",@"isTouching",@"isDragging",@"isHighlighted"]) {
        SEL s=NSSelectorFromString(key);
        Method m=class_getInstanceMethod(object_getClass(v),s);
        char t[8]={0};
        if (!m || method_getNumberOfArguments(m)!=2) continue;
        method_getReturnType(m,t,sizeof t);
        if ((*t=='B'||*t=='c') && ((BOOL (*)(id,SEL))objc_msgSend)(v,s)) return YES;
    }
    for (id gesture in getObj(v,"gestureRecognizers")) {
        SEL state=sel_registerName("state");
        if (![gesture respondsToSelector:state]) continue;
        NSInteger phase=((NSInteger (*)(id,SEL))objc_msgSend)(gesture,state);
        if (phase==1 || phase==2) return YES;
    }
    return NO;
}
static id socSliderIn(id view,unsigned depth) {
    if (!view || depth>8) return nil;
    if ([NSStringFromClass([view class]) containsString:@"Slider"] &&
        [view respondsToSelector:sel_registerName("setValue:")] &&
        [view respondsToSelector:sel_registerName("value")]) return view;
    for (id child in getObj(view,"subviews")) {
        id result=socSliderIn(child,depth+1);
        if (result) return result;
    }
    return nil;
}
// Only touch the value of the visible brightness control. Never generate a
// valueChanged event or write to UIScreen in response to an ALS sample.
static BOOL socReflect(id slider,NSData *data) {
    SocBrightness b;
    if (!socDecode(data,&b) || b.error || b.blank || !b.writes || !getObj(slider,"window") || socBusy(slider)) return NO;
    SEL set=sel_registerName("setValue:"), get=sel_registerName("value");
    Class cls=object_getClass(slider);
    Method setter=class_getInstanceMethod(cls,set), getter=class_getInstanceMethod(cls,get);
    if (!setter || !getter || method_getNumberOfArguments(setter)!=3 || method_getNumberOfArguments(getter)!=2) return NO;
    char t[8]={0}, r[8]={0};
    method_getArgumentType(setter,2,t,sizeof t);
    method_getReturnType(getter,r,sizeof r);
    if (*t!=*r || (*t!='d' && *t!='f')) return NO;
    double current=*t=='d' ? ((double (*)(id,SEL))objc_msgSend)(slider,get)
                          : ((float (*)(id,SEL))objc_msgSend)(slider,get);
    const double next=b.slider/65536.;
    if (!(current>=0. && current<=1.) || fabs(next-current)<1./512.) return NO;
    if (*t=='d') ((void (*)(id,SEL,double))objc_msgSend)(slider,set,next);
    else ((void (*)(id,SEL,float))objc_msgSend)(slider,set,(float)next);
    return YES;
}

static char socActiveKey;
static BOOL socIsDisplayCell(id obj) {
    Class cls=objc_lookUpClass("DBSBrightnessSliderCell");
    return cls && [obj isKindOfClass:cls];
}
static id socVisible(id obj) {
    return socIsDisplayCell(obj)?obj:getObj(obj,"viewIfLoaded");
}
static id socControl(id obj) {
    if(socIsDisplayCell(obj)) return getObj(obj,"control")?:socSliderIn(obj,0);
    return socSliderIn(socVisible(obj),0);
}
static void socTick(id controller,id token) {
    if (!controller || objc_getAssociatedObject(controller,&socActiveKey)!=token) return;
    id view=socVisible(controller);
    if (!getObj(view,"window")) {
        objc_setAssociatedObject(controller,&socActiveKey,nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        return;
    }
    __weak id weakController=controller;
    id slider=socControl(controller);
    __weak id weakSlider=slider;
    BOOL touched=socBusy(slider);
    void (^again)(int)=^(int delay) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,delay*(int64_t)NSEC_PER_MSEC),
            dispatch_get_main_queue(), ^{socTick(weakController,token);});
    };
    if (touched || !slider) {again(touched?350:600);return;}
    socReadAsync(^(NSData *data) {
        id strong=weakController;
        if (!strong || objc_getAssociatedObject(strong,&socActiveKey)!=token) return;
        SocBrightness b;
        if (!weakSlider || weakSlider!=socControl(strong)) {again(250);return;}
        if (!socDecode(data,&b)) {again(900);return;}
        if (socReflect(weakSlider,data)) {
            static dispatch_once_t once;
            dispatch_once(&once, ^{NSLog(@"[SocratesUI] brightness following panel in %@",[NSProcessInfo processInfo].processName);});
        }
        again(b.automatic && b.goal ? 68 : 250);
    });
}
static void socStartView(id controller) {
    if (objc_getAssociatedObject(controller,&socActiveKey) ||
        !getObj(socVisible(controller),"window")) return;
    id token=[NSObject new];
    objc_setAssociatedObject(controller,&socActiveKey,token,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    if(!socIsDisplayCell(controller)) {
        id slider=socControl(controller);
        if(slider && !socBusy(slider)) socReflect(slider,socRead());
    }
    socTick(controller,token);
}
static void (*socDidAppear)(id,SEL,BOOL);
static void (*socDidDisappear)(id,SEL,BOOL);
static void (*socDidLayout)(id,SEL);
static void socAppear(id obj,SEL sel,BOOL animated) {
    socDidAppear(obj,sel,animated);
    socStartView(obj);
}
static void socDisappear(id obj,SEL sel,BOOL animated) {
    socDidDisappear(obj,sel,animated);
    objc_setAssociatedObject(obj,&socActiveKey,nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
static void socLayout(id obj,SEL sel) {
    socDidLayout(obj,sel);
    socStartView(obj);
}
static BOOL socInstallDisplay(void) {
    static BOOL installed;
    if (installed) return YES;
    Class cls=objc_lookUpClass("CCUIDisplayModuleViewController");
    if (!cls) return NO;
    installed=hookClassMethodSafe(cls,sel_registerName("viewDidDisappear:"),(IMP)socDisappear,(IMP *)&socDidDisappear);
    if (!installed) return NO;
    hookClassMethodSafe(cls,sel_registerName("viewDidAppear:"),(IMP)socAppear,(IMP *)&socDidAppear);
    hookClassMethodSafe(cls,sel_registerName("viewDidLayoutSubviews"),(IMP)socLayout,(IMP *)&socDidLayout);
    NSLog(@"[SocratesUI] CC display installed");
    return YES;
}
// First boot from a build without the dedicated preference field. Replay a
// stable system maximum once only, and give a moving slider priority.
static BOOL socScreenAtMax(id screen) {
    SEL r=sel_registerName("brightness");
    return screen && [screen respondsToSelector:r] && [screen respondsToSelector:sel_registerName("setBrightness:")] &&
           ((CGFloat (*)(id,SEL))objc_msgSend)(screen,r)==1.;
}
static BOOL socBootReplay(id screen,NSData *data) {
    SocBrightness b;
    if (!socDecode(data,&b) || b.blank || b.error || b.saved || b.wake || b.level==2047 || b.goal ||
        screen!=getObj(objc_getClass("UIScreen"),"mainScreen") || !socScreenAtMax(screen)) return NO;
    SEL s=sel_registerName("setBrightness:");
    void (*write)(id,SEL,CGFloat)=(void *)objc_msgSend;
    write(screen,s,2046./2047.);
    write(screen,s,1.);
    return YES;
}
static void socBrightnessStart(BOOL spring) {
    if (!socInstallDisplay()) {
        __block id observer=nil;
        NSNotificationCenter *nc=[NSNotificationCenter defaultCenter];
        observer=[nc addObserverForName:NSBundleDidLoadNotification object:nil queue:nil
            usingBlock:^(__unused NSNotification *note) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (observer && socInstallDisplay()) {
                        [[NSNotificationCenter defaultCenter] removeObserver:observer]; observer=nil;
                    }
                });
            }];
        for (int i=1;i<=64;i*=2)
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,i*(int64_t)NSEC_PER_SEC),dispatch_get_main_queue(),^{socInstallDisplay();});
    }
    if (!spring) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,3*(int64_t)NSEC_PER_SEC),dispatch_get_main_queue(), ^{
        id screen=getObj(objc_getClass("UIScreen"),"mainScreen");
        if (!socScreenAtMax(screen)) return;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC),dispatch_get_main_queue(), ^{
            socReadAsync(^(NSData *data) {
                if (socBootReplay(screen,data)) NSLog(@"[SocratesUI] restored boot maximum");
            });
        });
    });
}

#include "Settings.inc"
