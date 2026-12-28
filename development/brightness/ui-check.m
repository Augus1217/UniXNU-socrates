#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <objc/runtime.h>
#import <CoreGraphics/CoreGraphics.h>
#include <assert.h>
#define SOC_UI_TEST 1
static NSData *sample=nil;
static int commands=0;
static BOOL lastMode=NO;
static NSData *socRead(void) {return sample;}
static BOOL acceptCommand=YES;
static BOOL socWriteAuto(BOOL on) {++commands;lastMode=on;return acceptCommand;}
#include "mock-glue.inc"
#include "Slider.inc"
@interface UIScreen : NSObject
@property(nonatomic) CGFloat brightness;
@end
static int nWrites;
@implementation UIScreen
+(id)mainScreen { static id screen; if (!screen) screen = [self new]; return screen; }
-(void)setBrightness:(CGFloat)x {_brightness=x; nWrites++;}
@end
@interface FakeSlider : NSObject
@property(nonatomic) float value;
@property(nonatomic) BOOL isTracking;
@property(nonatomic) NSObject *window;
@end
@implementation FakeSlider
@end
@interface LargeSlider : NSObject
@property(nonatomic) double value;
-(id)window;
@end
@implementation LargeSlider
-(id)window {return self;}
@end
@interface FakeView : NSObject
@property(nonatomic) NSArray *subviews;
-(id)window;
@end
@implementation FakeView
-(id)window {return self;}
@end
@interface BaseController : NSObject
@property(nonatomic) id viewIfLoaded;
-(void)viewDidLayoutSubviews;
-(void)viewDidAppear:(BOOL)animated;
-(void)viewDidDisappear:(BOOL)animated;
@end
@implementation BaseController
-(void)viewDidLayoutSubviews {}
-(void)viewDidAppear:(BOOL)animated {(void)animated;}
-(void)viewDidDisappear:(BOOL)animated {(void)animated;}
@end
@interface CCUIDisplayModuleViewController : BaseController
@end
@implementation CCUIDisplayModuleViewController
@end
@interface PSSpecifier : NSObject
@property(nonatomic,copy) NSString *identifier;
@property(nonatomic,weak) id target;
@property(nonatomic) SEL setter,getter;
@property(nonatomic) BOOL enabled;
@end
@implementation PSSpecifier
+(id)emptyGroupSpecifier {return [self new];}
-(void)setProperty:(NSNumber*)v forKey:(NSString*)key {
    assert([key isEqual:@"enabled"]);self.enabled=v.boolValue;
}
+(id)preferenceSpecifierNamed:(NSString *)title target:(id)obj set:(SEL)set get:(SEL)get
                      detail:(Class)detail cell:(NSInteger)kind edit:(Class)edit {
    assert(title.length>0 && !detail && !edit && kind==6);
    PSSpecifier *item=[self new];
    item.target=obj;item.setter=set;item.getter=get;
    return item;
}
@end
@interface AXDisplayController : BaseController
@property(nonatomic,copy) NSArray *specifiers;
@property(nonatomic) BOOL native;
@property(nonatomic) unsigned notified;
@end
@implementation AXDisplayController
-(void)filterBuddy:(NSMutableArray*)rows {assert(rows.count);}
-(void)rebuildFromNative {
    NSMutableArray *rows=[NSMutableArray arrayWithObject:[PSSpecifier new]];
    [self filterBuddy:rows];self.specifiers=[rows copy];
}
-(id)autoBrightnessEnabled:(id)spec {(void)spec;return @(self.native);}
-(void)setAutoBrightnessEnabled:(id)value specifier:(id)spec {
    (void)spec;self.native=[value boolValue];self.notified++;
}
-(void)reloadSpecifier:(id)row {assert([self.specifiers containsObject:row]);}
-(void)reloadSpecifiers {self.specifiers=@[[PSSpecifier new]];}
@end
@interface DBSBrightnessSliderCell : NSObject
@property(nonatomic) id window;
@property(nonatomic) FakeSlider *control;
@end
@implementation DBSBrightnessSliderCell
-(void)didMoveToWindow {}
-(void)refreshCellContentsWithSpecifier:(id)spec {(void)spec;}
@end
@interface DBSBrightnessManager : NSObject
@end
@implementation DBSBrightnessManager
-(id)backlightValue:(id)spec {(void)spec;return @0.93;}
@end
@interface DBSSettingsController : BaseController
@end
@implementation DBSSettingsController
@end
static NSData *packet(SocBrightness b) {
    return [NSData dataWithBytes:&b length:sizeof b];
}
int main(void) { @autoreleasepool {
    FakeSlider *f=[FakeSlider new];
    f.window=[NSObject new]; f.value=.9f;
    LargeSlider *wide=[LargeSlider new];
    FakeView *view=[FakeView new];
    view.subviews=@[f];
    assert(socSliderIn(view,0)==f);
    SocBrightness b={SOC_BL_MAGIC,564,0,socSlider(564),1,0,0,0,0,0,3,0,1};
    assert(!socReflect(f,nil) && !socReflect(f,[NSData data]));
    f.isTracking=YES;
    assert(!socReflect(f,packet(b)) && f.value==.9f);
    f.isTracking=NO;
    assert(socReflect(f,packet(b)) && fabs(f.value-.5)<.002);
    assert(!socReflect(f,packet(b)));
    assert(socReflect(wide,packet(b)) && fabs(wide.value-.5)<.002);
    f.value=.8; b.automatic=0; assert(socReflect(f,packet(b)) && fabs(f.value-.5)<.002);
    f.value=.8;
    b.automatic=1; b.blank=1; assert(!socReflect(f,packet(b)));
    b.blank=0; b.error=1; assert(!socReflect(f,packet(b)));
    b.error=0; b.magic=0; assert(!socReflect(f,packet(b)));
    b.magic=SOC_BL_MAGIC;
    socSettingsStart();assert(socAXInstalled && socSliderInstalled && socInstallSettings());
    DBSBrightnessManager *mgr=[DBSBrightnessManager new];
    assert([[mgr backlightValue:nil] isEqual:@0.93]);
    AXDisplayController *m=[AXDisplayController new];
    m.viewIfLoaded=view;
    PSSpecifier *base=[PSSpecifier new];base.identifier=@"UNCHANGED";
    m.specifiers=@[base];
    [m viewDidAppear:NO];
    assert(m.specifiers.count==1);
    [m setAutoBrightnessEnabled:@YES specifier:base];
    assert(m.native && m.notified==1 && !commands);
    sample=packet(b);
    assert([[mgr backlightValue:nil] isEqual:@0.5]);
    PSSpecifier *native=[PSSpecifier new];native.identifier=@"AUTO_BRIGHTNESS";
    m.specifiers=@[base,native];
    [m viewDidAppear:NO];[m viewDidAppear:NO];
    assert(m.specifiers.count==2 && m.specifiers[1]==native && native.enabled);
    [m reloadSpecifiers];
    [m viewDidAppear:NO]; [m viewDidAppear:YES];
    assert(m.specifiers.count==3);
    PSSpecifier *row=m.specifiers.lastObject;
    assert([row.identifier isEqual:socSwitchID] && row.target==m);
    assert([((id(*)(id,SEL,id))objc_msgSend)(m,row.getter,row) boolValue]);
    acceptCommand=NO;[m setAutoBrightnessEnabled:@NO specifier:row];
    assert(m.native && m.notified==1 && commands==1);
    acceptCommand=YES;
    ((void(*)(id,SEL,id,id))objc_msgSend)(m,row.setter,@NO,row);
    assert(commands==2 && !lastMode && !m.native && m.notified==2);
    b.enabled=0; b.automatic=0; b.level=40;b.slider=socSlider(40);sample=packet(b);
    for(int pass=0;pass<4;pass++){
        [m rebuildFromNative];
        NSArray *nativeRows=object_getIvar(m,class_getInstanceVariable(m.class,"_specifiers"));
        assert(nativeRows.count==3 && socSwitchIn(nativeRows) && m.specifiers==nativeRows);
        [m reloadSpecifiers];
        assert(m.specifiers.count==3 && socSwitchIn(m.specifiers));
        assert(m.specifiers==object_getIvar(m,class_getInstanceVariable(m.class,"_specifiers")));
        assert(![[m autoBrightnessEnabled:m.specifiers.lastObject] boolValue]);
    }
    row=m.specifiers.lastObject;
    assert([[mgr backlightValue:nil] isEqual:@0.0]);
    assert(![((id(*)(id,SEL,id))objc_msgSend)(m,row.getter,row) boolValue]);
    DBSBrightnessSliderCell *cell=[DBSBrightnessSliderCell new];
    cell.window=f.window;cell.control=f;
    [cell didMoveToWindow];
    assert(objc_getAssociatedObject(cell,&socActiveKey) && socControl(cell)==f);
    assert(!socReflect(f,sample) && socReflect(wide,sample) && f.value==0 && wide.value==0);
    f.isTracking=YES;f.value=.75;[cell refreshCellContentsWithSpecifier:nil];assert(f.value==.75);
    f.isTracking=NO;[cell refreshCellContentsWithSpecifier:nil];assert(f.value==0);
    puts("PASS repeated AX rebuilds with no viewDidAppear, toggle off, Settings first draw + external refresh");
    cell.window=nil;[cell didMoveToWindow];
    assert(!objc_getAssociatedObject(cell,&socActiveKey));
    ((void(*)(id,SEL,id,id))objc_msgSend)(m,row.setter,@YES,row);
    assert(commands==3 && lastMode && m.native && m.notified==3);
    puts("PASS Accessibility native/fallback switch, deduplication, failed write, manual + auto slider lifecycle");
    b.level=564;b.slider=socSlider(564);b.enabled=1;
    BaseController *vol=[BaseController new];
    vol.viewIfLoaded=view;
    CCUIDisplayModuleViewController *ctrl=[CCUIDisplayModuleViewController new];
    ctrl.viewIfLoaded=view;
    socBrightnessStart(NO);
    [vol viewDidAppear:NO]; [vol viewDidLayoutSubviews];
    assert(!objc_getAssociatedObject(vol,&socActiveKey));
    [ctrl viewDidAppear:NO]; [ctrl viewDidLayoutSubviews];
    assert(objc_getAssociatedObject(ctrl,&socActiveKey));
    [ctrl viewDidDisappear:YES];
    assert(!objc_getAssociatedObject(ctrl,&socActiveKey));
    assert(!nWrites);
    UIScreen *screen=[UIScreen mainScreen];
    for(int i=0;i<2047;++i) {
        screen.brightness=i/2047.; nWrites=0;
        assert(!socBootReplay(screen,packet(b)) && !nWrites);
    }
    screen.brightness=1.; nWrites=0;
    b.saved=500; assert(!socBootReplay(screen,packet(b)));
    b.saved=0; b.blank=1; assert(!socBootReplay(screen,packet(b)));
    b.blank=0; b.wake=1; assert(!socBootReplay(screen,packet(b)));
    b.wake=0; assert(!nWrites && socBootReplay(screen,packet(b)) && nWrites==2 && screen.brightness==1.);
    puts("PASS mock brightness view, drag exclusion, volume isolation, saved value and first-boot maximum");
} }
