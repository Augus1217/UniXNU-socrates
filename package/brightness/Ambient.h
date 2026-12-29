// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "../QcomQshAls.h"
// Both inputs are millilux. Rear ALS is ON_CHANGE, so a stable reading
// remains valid until the subscription is cleared. Never lower the front
// reading or let a rear spotlight alone drive a dark screen to full white.
static inline int32_t socDualLux(int32_t front,const uint32_t *rear) {
    if(front<0 || front>100000000 || !rear || !rear[0] || rear[2]!=3 ||
       rear[6]<1 || rear[6]>3 || rear[3]>100000000) return front;
    const uint32_t f=uint32_t(front);
    const uint32_t floor=rear[3]/2;
    if(floor<=f || floor<5000) return front;
    const uint32_t cap=2*f+50000;
    return int32_t(floor<cap?floor:cap);
}

// Sample the latest ON_CHANGE value on the panel work loop. AOSP uses both a
// short and a long weighted history and continuous, directional debounce.
// Units: milliseconds and millilux. No allocation in the event path.
struct SocAmbient {
    enum : unsigned { Short=2000, Long=10000, Up=4000, Down=8000, Count=104 };
    uint64_t times[Count]={};
    unsigned lux[Count]={}, head=0, count=0;
    unsigned fast=0, slow=0;
    int pending=0;
    uint64_t since=0;

    void reset() {count=0;head=0;pending=0;since=0;fast=slow=0;}
    unsigned mean(uint64_t now,unsigned horizon) const {
        uint64_t total=0;
        unsigned near=0;
        for(unsigned i=0;i<count && near<horizon;i++) {
            const unsigned idx=(head+Count-i)%Count;
            const uint64_t age=now-times[idx];
            const unsigned far=(age>=horizon || i+1==count)?horizon:unsigned(age);
            // Integral of a linearly decreasing weight over [near,far].
            total+=uint64_t(lux[idx])*(far-near)*(2*Long-near-far);
            near=far;
        }
        const unsigned scale=horizon*(2*Long-horizon);
        return unsigned((total+scale/2)/scale);
    }
    static int side(unsigned v,unsigned ref,bool manual) {
        const unsigned up=ref/(manual?3u:4u);
        const unsigned down=ref/3;
        const unsigned hi=up<10000?10000:up;
        const unsigned lo=down<8000?8000:down;
        if(v>ref && v-ref>=hi) return 1;
        if(v<ref && (ref-v>=lo || (ref>=4000 && v<=1000))) return -1;
        return 0;
    }
    void sample(int32_t sampleLux,int32_t ref,bool manual,uint64_t now) {
        if(sampleLux<0 || sampleLux>100000000) {reset();return;}
        if(count && now-times[head]<100) return;
        if(count && now-times[head]>1500) reset();
        head=(head+1)%Count;
        times[head]=now; lux[head]=unsigned(sampleLux);
        if(count<Count) ++count;
        fast=mean(now,Short); slow=mean(now,Long);
        const int dir=ref<0?0:side(lux[head],unsigned(ref),manual);
        if(dir!=pending) {pending=dir;since=now;}
    }
    bool eligible(int32_t ref,bool manual,uint64_t now) const {
        if(!count) return false;
        if(ref<0) return now-times[(head+Count-count+1)%Count]>=Short;
        if(!pending || now-since<(pending>0?Up:Down)) return false;
        return side(fast,unsigned(ref),manual)==pending && side(slow,unsigned(ref),manual)==pending;
    }
    unsigned goal() const {
        const unsigned mnits=sheng_als_curve_mnits(fast);
        const unsigned v=socLevel(int32_t((uint64_t(mnits)<<16)/1000));
        return v<SocMinVisible?unsigned(SocMinVisible):v;
    }
};
