// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <math.h>
#include <string.h>
typedef struct {uint32_t last, since, candidate, stable; int seen;} SocPose;
static inline unsigned socPosePush(SocPose *s,const uint32_t f[7],uint32_t now) {
    if(!f || f[2]!=1 || !f[0] || now-f[1]>550u) { *s=(SocPose){0};return 0; }
    if(s->seen && s->last==f[1])return s->stable;
    if(s->seen && f[1]-s->last>500u)*s=(SocPose){0};
    s->last=f[1]; s->seen=1;
    float a[3]; memcpy(a,f+3,sizeof a);
    float x=a[0],y=a[1],z=a[2],m=x*x+y*y+z*z;
    unsigned candidate=0;
    // Android sensor axes: positive Y toward the earpiece, X toward the right.
    // Report device orientation, not the inverse UIInterfaceOrientation.
    if(m>=49 && m<=169 && fabsf(z)<7.8f) {
        if(y>5.8f && y>fabsf(x)*1.35f) candidate=1;
        else if(fabsf(x)>5.8f && fabsf(x)>fabsf(y)*1.35f) candidate=x>0?3:4;
    }
    if(candidate!=s->candidate) {s->candidate=candidate; s->since=f[1];}
    if(candidate && f[1]-s->since>=200u)s->stable=candidate;
    return s->stable;
}
