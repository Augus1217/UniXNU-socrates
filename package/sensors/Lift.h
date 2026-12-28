// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// ADSP worker only. Units are thousandths of m/s^2; no FP in kernel.
typedef struct { uint32_t last,rest,move,view,blockedAt,flatAt; unsigned phase,settling,blocked,flat; } SocLift;
static inline int liftAxis(uint32_t bits) {
    unsigned e=(bits>>23)&255u;
    if(e<117u)return 0;
    if(e>131u)return 32000;
    int v=(int)(((uint64_t)((bits&0x7fffffu)|0x800000u)*1000u)>>(150u-e));
    return bits>>31?-v:v;
}
static inline int liftPush(SocLift *s,uint32_t t,int x,int y,int z,int clear) {
    if(t-s->last>450u)*s=(SocLift){0};
    s->last=t;

    int64_t g=(int64_t)x*x+(int64_t)y*y+(int64_t)z*z;
    int calm=g>=7600LL*7600 && g<=12200LL*12200;
    int resting=calm && x>-4600 && x<4600 && y>-4500 && y<4300 && z>7400;
    // A sideways pickup can briefly cover the sensor or produce a large
    // impulse. Preserve an armed gesture, never count that time as viewing.
    // Flat dwell is continuous. Renew it after a false start instead of
    // timing out in the middle of the next real pickup.
    if(!resting || !clear)s->flat=0;
    if(s->phase==2 && t-s->move>2400u)s->phase=0;
    if(!clear || g>18000LL*18000 || g<3000LL*3000 || z< -1100) {
        s->settling=0;
        if(!s->blocked){s->blocked=1;s->blockedAt=t;}
        if(t-s->blockedAt>=400u || (s->phase==1 && t-s->rest<160u))s->phase=0;
        return 0;
    }
    if(s->blocked && t-s->blockedAt>=400u)s->phase=0;
    s->blocked=0;
    if(resting) {
        if(!s->flat){s->flatAt=t;s->flat=1;}
        if(!s->phase || (s->phase==2 && t-s->flatAt>=160u)){
            s->phase=1;s->rest=s->flatAt;
        }
        s->settling=0;
        return 0;
    }
    if(s->phase==1){
        if(t-s->rest<160u){s->phase=0;return 0;}
        s->phase=2;s->move=t;s->settling=0;
    }
    if(s->phase!=2)return 0;
    // Pitch >= 30 degrees above flat, independent of acceleration magnitude.
    // Allow slight overshoot past vertical, but reject face-down and lateral turns.
    if(!calm || x>4900 || x< -4900 || y<4300 || 4LL*y*y<g || z< -1050) {
        s->settling=0;return 0;
    }
    if(!s->settling){s->settling=1;s->view=t;}
    if(t-s->view<80u)return 0;
    s->phase=0;
    return 1;
}
