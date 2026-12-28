#import <Foundation/Foundation.h>
#include <assert.h>
#define SOC_LIGHT_TEST 1
#include "Bridge.inc"
int main(void) {
    @autoreleasepool {
        unsigned n=0;
        assert([socExtractCommand(@YES,@"DisplayBrightnessAuto",&n) isEqual:socModeKey] && n==1);
        assert([socExtractCommand(@0,@"DisplayBrightnessAuto",&n) isEqual:socModeKey] && !n);
        assert(!socExtractCommand(@2,@"DisplayBrightnessAuto",&n));
        assert(!socExtractCommand(@0.5,@"DisplayBrightnessAuto",&n));
        assert(!socExtractCommand(@{@"DisplayAutoBrightnessActive":@1},@"DisplayAutoBrightnessStatus",&n));
        assert(!socExtractCommand(@0,@"DisplayBrightnessFactorWithFade",&n));
        assert(!socExtractCommand(@1,@"DisplayBrightness",&n));
        for(id v in @[@YES,@NO,@(-0.01),@1.1,@(NAN),@"0",NSNull.null])
            assert(!socExtractCommand(@{@"Brightness":v},@"DisplayBrightness",&n));
        for(unsigned p=0;p<=65536;p+=16)
            assert(socExtractCommand(@{@"Brightness":@(p/65536.)},@"DisplayBrightness",&n)==socHintKey && n==p);
        puts("PASS native auto preference, transient statuses ignored, valid slider hints only");
    }
}
