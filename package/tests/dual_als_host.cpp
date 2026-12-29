// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../brightness/Brightness.h"
#include <cassert>
#include <cstdio>

int main() {
    uint32_t rear[7]={170,0,3,59000,0,0,3};
    assert(socDualLux(70000,rear)==70000);
    assert(socDualLux(2000,rear)==29500);
    assert(socDualLux(-1,rear)==-1);
    assert(socDualLux(2000,nullptr)==2000);
    rear[6]=0;
    assert(socDualLux(2000,rear)==2000);
    rear[6]=3;
    rear[3]=0;
    assert(socDualLux(40000,rear)==40000);
    assert(socDualLux(0,rear)==0);
    rear[3]=100000000;
    assert(socDualLux(0,rear)==50000);
    rear[3]=100000001;
    assert(socDualLux(0,rear)==0);
    rear[3]=59000;
    SocAmbient filter;
    for(unsigned ms=0;ms<19000;ms+=100) {
        int32_t front=ms>=5000 && ms<11000?2000:70000;
        filter.sample(socDualLux(front,rear),70000,false,ms);
        assert(!filter.eligible(70000,false,ms));
    }
    for(unsigned ms=19000;ms<=29000;ms+=100)
        filter.sample(socDualLux(2000,rear),70000,false,ms);
    assert(filter.eligible(70000,false,29000));
    assert(filter.fast==29500 && filter.slow==29500);
    puts("PASS dual ALS: independent covers, dark, invalid, cap, debounce, sustained cover");
}
