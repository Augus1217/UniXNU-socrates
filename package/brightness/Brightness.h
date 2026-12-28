// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Equally spaced slider anchors. Keep the display, DBV mapping and UI inverse
// together. No floating point in the kernel.
static const unsigned socNits[]={2,18,44,82,132,200,284,384,500};
static inline unsigned socLevel(int32_t fixed) {
    if (fixed<=0) return 0;
    const uint64_t max=500ull<<16;
    unsigned v=(unsigned)(((uint64_t)fixed*2047+max/2)/max);
    return v<8?8:(v>2047?2047:v);
}
// E16IM on-device endpoints for the iOS 27 brightness-nits request.
// Direct DBVs, wake restores and light sensor targets are already panel levels.
enum { SocMinVisible=40, SocSliderFloor=546, SocOff=2048 };
static inline unsigned socManual(unsigned raw) {
    if (!raw) return 0;
    if (raw<=SocSliderFloor) return SocMinVisible;
    if (raw>=2047) return 2047;
    const unsigned range=2047-SocSliderFloor;
    return SocMinVisible+((raw-SocSliderFloor)*(2047-SocMinVisible)+range/2)/range;
}
// Backboardd on 24A446 reports SDR.nits = 132 + 368 * marketing / 500.
// Invert the same request -> panel map used for manual changes, including
// the low end. Do not reinterpret a panel DBV as a slider fraction.
static inline unsigned socSliderAnchor(unsigned index) {
    const unsigned scaled=132u*500u+368u*socNits[index];
    return socManual((scaled*2047u+125000u)/250000u);
}
static inline unsigned socSlider(unsigned dbv) {
    if (dbv<=SocMinVisible) return 0;
    if (dbv>=2047) return 65536;
    unsigned lo=SocMinVisible;
    for(unsigned i=1;i<9;i++) {
        const unsigned hi=socSliderAnchor(i);
        if(dbv<=hi) return (i-1)*8192+((dbv-lo)*8192+(hi-lo)/2)/(hi-lo);
        lo=hi;
    }
    return 65536;
}
#define SOC_BL_MAGIC 0x53424c32u
enum { SocManual=1,SocAuto=2,SocRestore=3 };
typedef struct {
    uint32_t magic, level, goal, slider, automatic, blank, manual, saved, wake, restores, writes, error, enabled;
} SocBrightness;
#ifdef __cplusplus
#include "Ambient.h"
// Before the first slider change, the OS may request its old brightness
// after ALS or resume. Don't send an isolated bright pulse to the panel.
// A real sequence of changing levels must not pay the entire delay.
struct SocFirstRise {
    unsigned raw=0, original=0, blocked=0, accepted=0, discarded=0;
    uint64_t deadline=0;
    bool settled=false;
    void cancel() {raw=0;deadline=0;}
    unsigned filter(unsigned v,unsigned current,uint64_t now) {
        if(settled) return v;
        if(raw) {
            const unsigned diff=current>original?current-original:original-current;
            if(diff>8) cancel();
        }
        if(raw) {
            if(v && socManual(v)<=original+8 && socManual(v)+8>=original) {
                cancel(); ++discarded; return 0;
            }
            if((!v || v==raw) && now<deadline) return 0;
            if(!v) v=raw;
            cancel();++accepted;settled=true;
            return v;
        }
        if(!v) return 0;
        const unsigned goal=socManual(v);
        if(goal>current+96) {
            raw=v;original=current;deadline=now+128;++blocked;
            return 0;
        }
        if(goal==current) return 0;
        settled=true;
        return v;
    }
};
struct SocRamp {
    unsigned from=0,to=0,steps=0,pos=0;
    void begin(unsigned current,unsigned goal) {
        from=current; to=goal; pos=0;
        unsigned distance=current>goal ? current-goal : goal-current;
        // Ease across successful writes, with slower dimming.
        unsigned count=goal>current ? 28+distance/38 : 38+distance/30;
        steps=distance<count?distance:count;
    }
    unsigned next() const {
        if(pos+1>=steps) return to;
        const unsigned x=(pos+1)*1024/steps;
        const unsigned ease=(x*x*(3072-2*x)+(1u<<19))>>20;
        return (from*(1024-ease)+to*ease+512)/1024;
    }
    bool advance() {
        if(pos<steps) ++pos;
        return pos<steps;
    }
};
// Private to the M11 work loop. Only settled manual changes and pre-sleep
// targets survive blanking. A zero request is a power event, not a setting.
struct SocChoice {
    unsigned preferred=0, stable=0, candidate=0;
    bool automatic=false, priorAutomatic=false;
    bool holding=false, holdCandidate=false;
    int32_t anchor=-1, candidateLux=-1;
    static constexpr unsigned ManualHold=30000;
    uint64_t commitAt=0, allowAls=0, guardUntil=0, priorAllowAls=0;
    void saved(unsigned v,uint64_t now) {
        if(!v || preferred) return;
        stable=preferred=v;
        holding=true; anchor=-1;
        allowAls=now+ManualHold;
    }
    void manual(unsigned v,uint64_t now,int32_t mlux,bool hold) {
        if(!v) return;
        if(!candidate) {priorAutomatic=automatic; priorAllowAls=allowAls;}
        candidate=v; commitAt=now+400;
        candidateLux=hold?mlux:-1; holdCandidate=hold;
        automatic=false;
        allowAls=now+(hold?ManualHold:3000);
        if(v==2047) commit(commitAt);
    }
    bool commit(uint64_t now) {
        if(!candidate || now<commitAt) return false;
        stable=preferred=candidate; candidate=0;
        holding=holdCandidate; anchor=candidateLux;
        return true;
    }
    void blank() {
        if(candidate) {
            automatic=priorAutomatic;
            allowAls=priorAllowAls;
        }
        candidate=0;
    }
    unsigned wake(uint64_t now,unsigned last) {
        blank();
        guardUntil=now+750;
        if(allowAls<now+3000) allowAls=now+3000;
        return stable?stable:(preferred?preferred:last);
    }
    bool allow(unsigned v,uint64_t now) const {
        return v && (!stable || now>=guardUntil);
    }
    bool autoReady(uint64_t now) const {
        return !candidate && now>=allowAls && now>=guardUntil;
    }
    void acceptAuto(unsigned v) {stable=v; automatic=true;}
};
#endif
