// SPDX-License-Identifier: BSD-2-Clause-Patent
// Socrates (Redmi K60 Pro, 1440x3200 @3x = 480x1066 pt) UI layout hooks:
// 1. Dynamic Island (ALL SystemAperture windows: SBSystemApertureWindow,
//    SBUISystemApertureSecureWindow, SBSystemApertureCurtainWindowScene):
//    Keep all internal Dynamic Island layout metrics untouched so the active pill,
//    metaball anchor, and secure curtain pill stay 100% aligned with zero double-layer.
//    Sweep existing & newly laid-out SystemAperture windows (because SocratesUI.dylib
//    loads lazily with Metal after initial boot layout) and shift their direct subviews
//    up by -8.83 pt (11.33 -> 2.5 pt) in upright portrait to cover the punch-hole camera.
// 2. Status bar (STUIStatusBar):
//    Shift leading (clock) left up to 42 pt & up 8 pt, and trailing (battery/Wi-Fi)
//    right up to 54 pt & up 8 pt in portrait, clamped to an 18 pt screen-edge margin
//    so expanding Dynamic Island never pushes clock/battery off-screen.
// 3. Keyboard dictation availability storm fix (UIDictationConnection /
//    UISystemKeyboardDockController):
//    Throttle high-frequency dictationConnnectionDidChangeAvailability: notifications
//    (2 s window) and guard/debounce updateDockItemsVisibility (250 ms + re-entrancy
//    guard) to prevent the 96-98% main-thread CPU storm in foreground apps when the
//    software keyboard is presented.
// Links Foundation, IOKit and CoreGraphics so non-UIKit daemons stay untouched.
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <objc/runtime.h>
#import <objc/message.h>
#import <dispatch/dispatch.h>
#import <mach/mach_time.h>
#import <stdlib.h>
#import <math.h>

static const CGFloat kIslandTopPt = 2.5;         // Target Dynamic Island top edge (~7.5 px)
static const CGFloat kIslandShiftYPt = -8.83;    // Uniform upward shift (11.33 -> 2.5 pt)
static const CGFloat kLeadingShiftXPt = 42.0;
static const CGFloat kTrailingShiftXPt = 54.0;
static const CGFloat kStatusShiftYPt = -8.0;     // Status bar up by 8 pt to align with Island
static const CGFloat kStatusEdgeMarginPt = 18.0; // Min distance from left/right screen edge

static CGRect (*origSensorAreaRect)(id, SEL);
static void (*origStatusBarLayout)(id, SEL);
static void (*origContainerSetCenter)(id, SEL, CGPoint);
static void (*origApertureVCLayout)(id, SEL);
static void (*origCurtainVCLayout)(id, SEL);

static BOOL gStatusProviderHooked = NO;
static BOOL gStatusBarHooked = NO;
static BOOL gContainerHooked = NO;
static BOOL gApertureVCHooked = NO;
static BOOL gCurtainVCHooked = NO;

// Safely hook an instance method on `cls` ONLY (never mutating a superclass method).
static BOOL hookClassMethodSafe(Class cls, SEL sel, IMP newImp, IMP *origOut) {
    if (!cls || !sel || !newImp) return NO;
    unsigned int count = 0;
    Method *list = class_copyMethodList(cls, &count);
    Method ownMethod = NULL;
    for (unsigned int i = 0; i < count; i++) {
        if (method_getName(list[i]) == sel) {
            ownMethod = list[i];
            break;
        }
    }
    free(list);
    if (ownMethod) {
        IMP oldImp = method_setImplementation(ownMethod, newImp);
        if (origOut) *origOut = oldImp;
        return YES;
    }
    Method superMethod = class_getInstanceMethod(cls, sel);
    if (!superMethod) return NO;
    IMP oldImp = method_getImplementation(superMethod);
    const char *types = method_getTypeEncoding(superMethod);
    if (origOut) *origOut = oldImp;
    return class_addMethod(cls, sel, newImp, types);
}

static inline CGRect getBounds(id view) {
    return ((CGRect (*)(id, SEL))objc_msgSend)(view, sel_registerName("bounds"));
}
static inline CGPoint getCenter(id view) {
    return ((CGPoint (*)(id, SEL))objc_msgSend)(view, sel_registerName("center"));
}
static inline CGAffineTransform getTransform(id view) {
    return ((CGAffineTransform (*)(id, SEL))objc_msgSend)(view, sel_registerName("transform"));
}
static inline id getObj(id target, const char *selName) {
    SEL s = sel_registerName(selName);
    if (![target respondsToSelector:s]) return nil;
    return ((id (*)(id, SEL))objc_msgSend)(target, s);
}

static void applyPortraitShiftToView(id view) {
    if (!view) return;
    SEL setXfSel = sel_registerName("setTransform:");
    if (![view respondsToSelector:setXfSel]) return;
    CGRect b = getBounds(view);
    CGAffineTransform xf = getTransform(view);
    BOOL upright = (fabs(xf.a - 1.0) < 0.001 && fabs(xf.d - 1.0) < 0.001 &&
                    fabs(xf.b) < 0.001 && fabs(xf.c) < 0.001);
    if (!upright) return;
    CGFloat targetTy = (b.size.height > b.size.width && b.size.width >= 320.0)
        ? kIslandShiftYPt
        : 0.0;
    if (fabs(xf.ty - targetTy) > 0.01) {
        xf.ty = targetTy;
        ((void (*)(id, SEL, CGAffineTransform))objc_msgSend)(view, setXfSel, xf);
    }
}

static BOOL isSystemApertureWindow(id win) {
    if (!win) return NO;
    const char *wname = object_getClassName(win);
    if (wname && strstr(wname, "SystemAperture") != NULL) return YES;
    id scene = getObj(win, "windowScene");
    if (scene) {
        const char *sname = object_getClassName(scene);
        if (sname && strstr(sname, "SystemAperture") != NULL) return YES;
    }
    id rvc = getObj(win, "rootViewController");
    if (rvc) {
        const char *rname = object_getClassName(rvc);
        if (rname && strstr(rname, "SystemAperture") != NULL) return YES;
    }
    return NO;
}

static void shiftApertureWindow(id win) {
    if (!isSystemApertureWindow(win)) return;
    id subs = getObj(win, "subviews");
    if (subs && [subs respondsToSelector:@selector(countByEnumeratingWithState:objects:count:)]) {
        for (id sub in (id<NSFastEnumeration>)subs) {
            applyPortraitShiftToView(sub);
        }
    }
}

static void sweepAllSystemApertureWindows(void) {
    if (![NSThread isMainThread]) return;
    @try {
        Class winCls = objc_getClass("UIWindow");
        SEL allWinSel = sel_registerName("allWindowsIncludingInternalWindows:onlyVisibleWindows:");
        if (winCls && [winCls respondsToSelector:allWinSel]) {
            id wins = ((id (*)(Class, SEL, BOOL, BOOL))objc_msgSend)(winCls, allWinSel, YES, NO);
            if (wins && [wins respondsToSelector:@selector(countByEnumeratingWithState:objects:count:)]) {
                for (id w in (id<NSFastEnumeration>)wins) {
                    shiftApertureWindow(w);
                }
            }
        }
        Class appCls = objc_getClass("UIApplication");
        if (appCls) {
            id app = ((id (*)(Class, SEL))objc_msgSend)(appCls, sel_registerName("sharedApplication"));
            id scenes = getObj(app, "connectedScenes");
            if (scenes && [scenes respondsToSelector:@selector(countByEnumeratingWithState:objects:count:)]) {
                for (id sc in (id<NSFastEnumeration>)scenes) {
                    id wins = getObj(sc, "windows");
                    if (wins && [wins respondsToSelector:@selector(countByEnumeratingWithState:objects:count:)]) {
                        for (id w in (id<NSFastEnumeration>)wins) {
                            shiftApertureWindow(w);
                        }
                    }
                }
            }
        }
    } @catch (__unused NSException *e) {}
}

static void hookedContainerSetCenter(id self, SEL _cmd, CGPoint center) {
    origContainerSetCenter(self, _cmd, center);
    sweepAllSystemApertureWindows();
}

static void hookedApertureVCLayout(id self, SEL _cmd) {
    origApertureVCLayout(self, _cmd);
    sweepAllSystemApertureWindows();
}

static void hookedCurtainVCLayout(id self, SEL _cmd) {
    origCurtainVCLayout(self, _cmd);
    sweepAllSystemApertureWindows();
}

static CGRect rawRectInView(id v, id targetView) {
    CGRect b = getBounds(v);
    CGPoint c = getCenter(v);
    CGRect raw = CGRectMake(c.x - b.size.width * 0.5,
                            c.y - b.size.height * 0.5,
                            b.size.width,
                            b.size.height);
    id sv = getObj(v, "superview");
    if (!sv || sv == targetView) return raw;
    SEL convSel = sel_registerName("convertRect:toView:");
    if ([sv respondsToSelector:convSel]) {
        return ((CGRect (*)(id, SEL, CGRect, id))objc_msgSend)(sv, convSel, raw, targetView);
    }
    return raw;
}

static void shiftDisplayItemsClamped(id statusBar, NSDictionary *regions, NSString *key,
                                     CGFloat desiredDx, CGFloat dy, CGFloat barWidth) {
    id region = [regions objectForKey:key];
    if (!region) return;
    id enabledItems = getObj(region, "enabledDisplayItems");
    id allItems = getObj(region, "displayItems");
    id measureItems = enabledItems ? enabledItems : allItems;
    if (!measureItems || ![measureItems respondsToSelector:@selector(countByEnumeratingWithState:objects:count:)]) return;

    NSMutableSet *viewSet = [NSMutableSet set];
    CGFloat unionMinX = 1e9;
    CGFloat unionMaxX = -1e9;
    for (id item in (id<NSFastEnumeration>)measureItems) {
        id v = getObj(item, "view");
        if (!v) continue;
        [viewSet addObject:v];
        CGRect r = rawRectInView(v, statusBar);
        if (r.size.width > 0.5 && r.size.height > 0.5) {
            if (CGRectGetMinX(r) < unionMinX) unionMinX = CGRectGetMinX(r);
            if (CGRectGetMaxX(r) > unionMaxX) unionMaxX = CGRectGetMaxX(r);
        }
    }
    if (allItems && allItems != measureItems &&
        [allItems respondsToSelector:@selector(countByEnumeratingWithState:objects:count:)]) {
        for (id item in (id<NSFastEnumeration>)allItems) {
            id v = getObj(item, "view");
            if (v) [viewSet addObject:v];
        }
    }
    if (viewSet.count == 0) return;

    CGFloat dx = desiredDx;
    if (desiredDx < 0.0 && unionMinX < 1e8) {
        CGFloat minAllowedDx = kStatusEdgeMarginPt - unionMinX;
        if (dx < minAllowedDx) dx = minAllowedDx;
        if (dx > 0.0) dx = 0.0;
    } else if (desiredDx > 0.0 && unionMaxX > -1e8 && barWidth > 0.0) {
        CGFloat maxAllowedDx = (barWidth - kStatusEdgeMarginPt) - unionMaxX;
        if (dx > maxAllowedDx) dx = maxAllowedDx;
        if (dx < 0.0) dx = 0.0;
    }

    CGAffineTransform xf = (dx == 0.0 && dy == 0.0)
        ? CGAffineTransformIdentity
        : CGAffineTransformMakeTranslation(dx, dy);
    SEL setXfSel = sel_registerName("setTransform:");
    for (id v in viewSet) {
        if ([v respondsToSelector:setXfSel] && !CGAffineTransformEqualToTransform(getTransform(v), xf)) {
            ((void (*)(id, SEL, CGAffineTransform))objc_msgSend)(v, setXfSel, xf);
        }
    }
}

static void applyStatusBarOffsets(id self) {
    @try {
        CGSize sz = getBounds(self).size;
        id regionsObj = getObj(self, "regions");
        if (![regionsObj isKindOfClass:[NSDictionary class]]) return;
        NSDictionary *regions = (NSDictionary *)regionsObj;
        BOOL portrait = (sz.width >= 320.0 && sz.width <= 540.0);
        for (id kObj in regions) {
            if (![kObj isKindOfClass:[NSString class]]) continue;
            NSString *key = (NSString *)kObj;
            NSString *low = key.lowercaseString;
            if ([low containsString:@"expanded"]) continue;
            if ([low containsString:@"leading"] || [low containsString:@"pill"]) {
                shiftDisplayItemsClamped(self, regions, key,
                                         portrait ? -kLeadingShiftXPt : 0.0,
                                         portrait ? kStatusShiftYPt : 0.0, sz.width);
            } else if ([low containsString:@"trailing"] || [low containsString:@"systemupdates"]) {
                shiftDisplayItemsClamped(self, regions, key,
                                         portrait ? kTrailingShiftXPt : 0.0,
                                         portrait ? kStatusShiftYPt : 0.0, sz.width);
            }
        }
    } @catch (__unused NSException *e) {}
}

// A Focus item may be attached after the initial layout. Remember live bars
// weakly and reconcile once UIKit has finished updating the region's items.
static NSHashTable *liveBars;
static BOOL refreshPending;

static void scheduleStatusRefresh(void) {
    if (refreshPending) return;
    refreshPending = YES;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 120 * NSEC_PER_MSEC),
                   dispatch_get_main_queue(), ^{
        @try {
            for (id bar in liveBars.allObjects) {
                if (getObj(bar, "window")) applyStatusBarOffsets(bar);
                else [liveBars removeObject:bar];
            }
        } @finally {
            refreshPending = NO;
        }
    });
}

static void rememberBar(id bar) {
    if (!liveBars) liveBars = [NSHashTable weakObjectsHashTable];
    if (![liveBars containsObject:bar]) {
        [liveBars addObject:bar];
        scheduleStatusRefresh();
    }
}

static void hookedStatusBarLayout(id self, SEL _cmd) {
    origStatusBarLayout(self, _cmd);
    rememberBar(self);
    applyStatusBarOffsets(self);
}

static void (*origBarMoved)(id, SEL);
static void hookedBarMoved(id self, SEL _cmd) {
    origBarMoved(self, _cmd);
    if (getObj(self, "window")) {
        rememberBar(self);
        applyStatusBarOffsets(self);
        scheduleStatusRefresh();
    } else [liveBars removeObject:self];
}

static void (*origBarUpdateItems)(id, SEL, id, id, id);
static void hookedBarUpdateItems(id self, SEL _cmd, id data, id style, id anims) {
    origBarUpdateItems(self, _cmd, data, style, anims);
    rememberBar(self);
    applyStatusBarOffsets(self);
}

static void (*origBarUpdateAnims)(id, SEL, id);
static void hookedBarUpdateAnims(id self, SEL _cmd, id anims) {
    origBarUpdateAnims(self, _cmd, anims);
    rememberBar(self);
    applyStatusBarOffsets(self);
}

static void (*origRegionSetItems)(id, SEL, id);
static void hookedRegionSetItems(id self, SEL _cmd, id items) {
    origRegionSetItems(self, _cmd, items);
    id bar = getObj(self, "statusBar");
    if (bar) {
        rememberBar(bar);
        applyStatusBarOffsets(bar);
    }
}

// Only run this bounded search at startup/activation, never during a pan.
static void findBars(id view, Class cls, unsigned depth, unsigned *budget) {
    if (!*budget || depth > 14) return;
    --*budget;
    if ([view isKindOfClass:cls]) {
        rememberBar(view);
        return;
    }
    for (id sub in getObj(view, "subviews")) {
        if (!*budget) break;
        findBars(sub, cls, depth+1, budget);
    }
}

static void refreshExistingBars(void) {
    @try {
        Class cls = objc_getClass("STUIStatusBar");
        if (!cls) return;
        Class wc = objc_getClass("UIWindow");
        SEL all = sel_registerName("allWindowsIncludingInternalWindows:onlyVisibleWindows:");
        NSMutableOrderedSet *windows = [NSMutableOrderedSet orderedSet];
        if ([wc respondsToSelector:all]) {
            id list = ((id (*)(Class, SEL, BOOL, BOOL))objc_msgSend)(wc, all, YES, NO);
            for (id w in list) [windows addObject:w];
        }
        id app = getObj(objc_getClass("UIApplication"), "sharedApplication");
        for (id scene in getObj(app, "connectedScenes"))
            for (id w in getObj(scene, "windows")) [windows addObject:w];
        for (id w in windows) {
            unsigned budget = 300;
            findBars(w, cls, 0, &budget);
        }
        scheduleStatusRefresh();
    } @catch (__unused NSException *e) {}
}

static CGRect hookedSensorAreaRect(id self, SEL _cmd) {
    CGRect r = origSensorAreaRect(self, _cmd);
    if (r.origin.y > kIslandTopPt && r.size.width > 0.0) {
        r.origin.y = kIslandTopPt;
    }
    return r;
}

// ---------- Fix iOS 27 UIDictationConnection / UISystemKeyboardDockController CPU storm ----------
static mach_timebase_info_data_t gDictTb;
static void (*origDictAvailChanged)(id, SEL, id);
static void (*origDockUpdateVis)(id, SEL);
static BOOL gDictHooked = NO;
static uint64_t gLastDictNs = 0;
static uint64_t gLastDockNs = 0;
static BOOL gInDockUpdate = NO;

static inline uint64_t dictNowNs(void) {
    return mach_absolute_time() * gDictTb.numer / gDictTb.denom;
}

static void hookedDictAvailChanged(id self, SEL _cmd, id arg) {
    uint64_t now = dictNowNs();
    if (gLastDictNs != 0 && (now - gLastDictNs) < 2000000000ULL) return;
    gLastDictNs = now;
    origDictAvailChanged(self, _cmd, arg);
}

static void hookedDockUpdateVis(id self, SEL _cmd) {
    if (gInDockUpdate) return;
    uint64_t now = dictNowNs();
    if (gLastDockNs != 0 && (now - gLastDockNs) < 250000000ULL) return;
    gLastDockNs = now;
    gInDockUpdate = YES;
    origDockUpdateVis(self, _cmd);
    gInDockUpdate = NO;
}

static void installDictationStormFix(void) {
    if (gDictHooked) return;
    mach_timebase_info(&gDictTb);
    Class dc = objc_getClass("UIDictationConnection");
    Class dctrl = objc_getClass("UIDictationController");
    Class dock = objc_getClass("UISystemKeyboardDockController");
    BOOL ok1 = NO, ok2 = NO;
    SEL availSel = sel_registerName("dictationConnnectionDidChangeAvailability:");
    if (dc && class_getInstanceMethod(dc, availSel)) {
        ok1 = hookClassMethodSafe(dc, availSel, (IMP)hookedDictAvailChanged, (IMP *)&origDictAvailChanged);
    } else if (dctrl && class_getInstanceMethod(dctrl, availSel)) {
        ok1 = hookClassMethodSafe(dctrl, availSel, (IMP)hookedDictAvailChanged, (IMP *)&origDictAvailChanged);
    }
    if (dock) {
        ok2 = hookClassMethodSafe(dock, sel_registerName("updateDockItemsVisibility"),
                                  (IMP)hookedDockUpdateVis, (IMP *)&origDockUpdateVis);
    }
    if (ok1 || ok2) gDictHooked = YES;
}

static const CGFloat kDisplayCornerRadiusMaxPt = 24.0;

static BOOL gClassicModeHooked = NO;
static BOOL gCornerRadiusHooked = NO;

static BOOL hookedDisablesClassicMode(__unused id self, __unused SEL _cmd) {
    return YES;
}
static long long hookedClassicModeNone(__unused id self, __unused SEL _cmd) {
    return 0; // SBApplicationClassicModeNone -> native 1440x3200 full screen
}
static BOOL hookedIsClassicNo(__unused id self, __unused SEL _cmd) {
    return NO;
}

static void installFullScreenHooks(void) {
    if (gClassicModeHooked) return;
    Class infoCls = objc_getClass("SBApplicationInfo");
    Class appCls = objc_getClass("SBApplication");
    if (!infoCls && !appCls) return;
    if (infoCls) {
        hookClassMethodSafe(infoCls, sel_registerName("disablesClassicMode"),
                            (IMP)hookedDisablesClassicMode, NULL);
    }
    if (appCls) {
        hookClassMethodSafe(appCls, sel_registerName("_defaultClassicMode"),
                            (IMP)hookedClassicModeNone, NULL);
        hookClassMethodSafe(appCls, sel_registerName("_classicModeFromSupportedTypes"),
                            (IMP)hookedClassicModeNone, NULL);
        hookClassMethodSafe(appCls, sel_registerName("_classicMode"),
                            (IMP)hookedClassicModeNone, NULL);
        hookClassMethodSafe(appCls, sel_registerName("classicMode"),
                            (IMP)hookedClassicModeNone, NULL);
        hookClassMethodSafe(appCls, sel_registerName("isClassic"),
                            (IMP)hookedIsClassicNo, NULL);
    }
    gClassicModeHooked = YES;
}

#define SOC_CORNER_HOOK(IDX) \
    static CGFloat (*origCorner_##IDX)(id, SEL); \
    static CGFloat hookedCorner_##IDX(id self, SEL _cmd) { \
        CGFloat r = origCorner_##IDX ? origCorner_##IDX(self, _cmd) : 0.0; \
        return (r > kDisplayCornerRadiusMaxPt) ? kDisplayCornerRadiusMaxPt : r; \
    }

SOC_CORNER_HOOK(9)
SOC_CORNER_HOOK(10)

static CGFloat (*origCornerArg_0)(id, SEL, id);
static CGFloat hookedCornerArg_0(id self, SEL _cmd, id arg) {
    CGFloat r = origCornerArg_0 ? origCornerArg_0(self, _cmd, arg) : 0.0;
    return (r > kDisplayCornerRadiusMaxPt) ? kDisplayCornerRadiusMaxPt : r;
}
static CGFloat (*origCornerArg_1)(id, SEL, id);
static CGFloat hookedCornerArg_1(id self, SEL _cmd, id arg) {
    CGFloat r = origCornerArg_1 ? origCornerArg_1(self, _cmd, arg) : 0.0;
    return (r > kDisplayCornerRadiusMaxPt) ? kDisplayCornerRadiusMaxPt : r;
}
static CGFloat (*origCornerArg_2)(id, SEL, id);
static CGFloat hookedCornerArg_2(id self, SEL _cmd, id arg) {
    CGFloat r = origCornerArg_2 ? origCornerArg_2(self, _cmd, arg) : 0.0;
    return (r > kDisplayCornerRadiusMaxPt) ? kDisplayCornerRadiusMaxPt : r;
}

static void installDisplayCornerRadiusHooks(void) {
    // Only clamp SpringBoard FluidSwitcher transition corner radii so app open/close
    // animations match K60 Pro's bezel without breaking SBSystemAperture (Dynamic Island)
    // pill corner radius (which depends on UIScreen._displayCornerRadius).
    static BOOL done[5] = {0};
    struct { const char *cls; const char *sel; IMP imp; IMP *orig; } targets[] = {
        { "SBFluidSwitcherViewController", "displayCornerRadius", (IMP)hookedCorner_9, (IMP *)&origCorner_9 },
        { "SBSwitcherModifier", "displayCornerRadius", (IMP)hookedCorner_10, (IMP *)&origCorner_10 },
        { "SBFluidSwitcherViewController", "cornerRadiusForAppLayout:", (IMP)hookedCornerArg_0, (IMP *)&origCornerArg_0 },
        { "SBFluidSwitcherViewController", "bestSupportedDefaultCornerRadiusForAppLayout:", (IMP)hookedCornerArg_1, (IMP *)&origCornerArg_1 },
        { "SBFluidSwitcherViewController", "bestSupportedDefaultCornerRadiusForDisplayItem:", (IMP)hookedCornerArg_2, (IMP *)&origCornerArg_2 },
    };
    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        if (done[i]) continue;
        Class cls = objc_getClass(targets[i].cls);
        SEL sel = sel_registerName(targets[i].sel);
        if (cls && class_getInstanceMethod(cls, sel)) {
            if (hookClassMethodSafe(cls, sel, targets[i].imp, targets[i].orig)) {
                done[i] = YES;
            }
        }
    }
    gCornerRadiusHooked = YES;
}

static void installHooks(void) {
    installFullScreenHooks();
    installDisplayCornerRadiusHooks();
    if (!gStatusProviderHooked) {
        Class cls = objc_getClass("STUIStatusBarVisualProvider_DynamicSplit");
        if (cls) {
            hookClassMethodSafe(cls, sel_registerName("sensorAreaRect"),
                                (IMP)hookedSensorAreaRect, (IMP *)&origSensorAreaRect);
            gStatusProviderHooked = YES;
        }
    }
    if (!gStatusBarHooked) {
        Class cls = objc_getClass("STUIStatusBar");
        if (cls) {
            gStatusBarHooked = hookClassMethodSafe(cls, sel_registerName("layoutSubviews"),
                                (IMP)hookedStatusBarLayout, (IMP *)&origStatusBarLayout);
            if (gStatusBarHooked) {
                hookClassMethodSafe(cls, sel_registerName("didMoveToWindow"),
                                    (IMP)hookedBarMoved, (IMP *)&origBarMoved);
                SEL updItems = sel_registerName("_updateDisplayedItemsWithData:styleAttributes:extraAnimations:");
                if (class_getInstanceMethod(cls, updItems))
                    hookClassMethodSafe(cls, updItems, (IMP)hookedBarUpdateItems, (IMP *)&origBarUpdateItems);
                SEL updAnims = sel_registerName("updateWithAnimations:");
                if (class_getInstanceMethod(cls, updAnims))
                    hookClassMethodSafe(cls, updAnims, (IMP)hookedBarUpdateAnims, (IMP *)&origBarUpdateAnims);
            }
        }
        Class regCls = objc_getClass("STUIStatusBarRegion");
        if (regCls) {
            SEL setItems = sel_registerName("setDisplayItems:");
            if (class_getInstanceMethod(regCls, setItems))
                hookClassMethodSafe(regCls, setItems, (IMP)hookedRegionSetItems, (IMP *)&origRegionSetItems);
        }
    }
    if (!gContainerHooked) {
        Class cls = objc_getClass("SBSystemApertureContainerView");
        if (cls) {
            hookClassMethodSafe(cls, sel_registerName("setCenter:"),
                                (IMP)hookedContainerSetCenter, (IMP *)&origContainerSetCenter);
            gContainerHooked = YES;
        }
    }
    if (!gApertureVCHooked) {
        Class cls = objc_getClass("SBSystemApertureViewController");
        if (cls) {
            hookClassMethodSafe(cls, sel_registerName("viewDidLayoutSubviews"),
                                (IMP)hookedApertureVCLayout, (IMP *)&origApertureVCLayout);
            gApertureVCHooked = YES;
        }
    }
    if (!gCurtainVCHooked) {
        Class cls = objc_getClass("SBSystemApertureCurtainViewController");
        if (cls) {
            hookClassMethodSafe(cls, sel_registerName("viewDidLayoutSubviews"),
                                (IMP)hookedCurtainVCLayout, (IMP *)&origCurtainVCLayout);
            gCurtainVCHooked = YES;
        }
    }
    refreshExistingBars();
    installDictationStormFix();
    sweepAllSystemApertureWindows();
}

#include "Slider.inc"
#include "Rotation.inc"
#include "CallRoute.inc"

__attribute__((constructor)) static void socratesUIInit(void) {
    const char *prog = getprogname();
    if((prog && !strcmp(prog,"InCallService")) ||
       (objc_getClass("PHAudioDeviceController") && [NSBundle.mainBundle.bundleIdentifier isEqualToString:@"com.apple.InCallService"])){
        NSLog(@"[SocRoute] loaded=1");
        for(int t=0;t<10;t++)dispatch_after(dispatch_time(DISPATCH_TIME_NOW,t*500*NSEC_PER_MSEC),dispatch_get_main_queue(),^{socCallSetup();});
        return;
    }
    @autoreleasepool {
        if (!objc_getClass("UIWindow")) return;
        dispatch_async(dispatch_get_main_queue(), ^{
            installHooks();
            NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
            for (NSString *name in @[@"UIApplicationDidBecomeActiveNotification",
                                     @"UIApplicationProtectedDataDidBecomeAvailable",
                                     @"UISceneDidActivateNotification"]) {
                [nc addObserverForName:name object:nil queue:[NSOperationQueue mainQueue]
                            usingBlock:^(__unused NSNotification *note) {
                    if (!refreshPending) refreshExistingBars();
                }];
            }
        });
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(500 * NSEC_PER_MSEC)),
                       dispatch_get_main_queue(), ^{
            installHooks();
        });
        NSString *process=[NSProcessInfo processInfo].processName;
        BOOL spring=[process isEqualToString:@"SpringBoard"];
        if ([process isEqualToString:@"Preferences"]) {
            if ([NSThread isMainThread]) socSettingsStart();
            else dispatch_async(dispatch_get_main_queue(), ^{socSettingsStart();});
        }
        if (spring || [process isEqualToString:@"ControlCenter"]) {
            dispatch_async(dispatch_get_main_queue(), ^{ socBrightnessStart(spring); if(spring) socRotationStart(); });
        }
        if (spring) {
            for (int delay = 5; delay <= 20; delay *= 2)
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, delay * (int64_t)NSEC_PER_SEC),
                               dispatch_get_main_queue(), ^{ installHooks(); });
        }
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2000 * NSEC_PER_MSEC)),
                       dispatch_get_main_queue(), ^{
            installHooks();
        });
    }
}
