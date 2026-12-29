// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// HID Usage Tables 1.5 sec. 23.12/23.13. Default units with exponent -3.
// Integer-only conversion: never use SIMD/FP registers in the kernel.
static inline bool motionScale(unsigned kind,uint32_t bits,int32_t *out) {
    unsigned exp=(bits>>23)&255u;
    if(kind>=3 || exp==255)return false;
    // signed milli-g, milli-degrees/s, milli-microtesla; multipliers in Q16
    const uint64_t factor[]={6682812ull,3754936206ull,65536000ull};
    uint64_t numerator=((bits&0x7fffffu)|0x800000u)*factor[kind];
    uint64_t value=0;
    if(exp>=166)return false;
    if(exp>102){
        unsigned shift=166-exp;
        value=(numerator+(1ull<<(shift-1)))>>shift;
    }
    if(value>2147483647ull)return false;
    // Convert SSC specific force to CoreMotion gravity only in the HID report.
    *out=((bits>>31) ^ (kind==0))?-(int32_t)value:(int32_t)value;
    return true;
}
static constexpr uint8_t usageMotion[]={0x73,0x7a,0x8b};
static constexpr uint8_t axesMotion[]={0x53,0x57,0x85};
static inline void motionDescriptor(unsigned i,uint8_t (&b)[34]){
    uint8_t x=axesMotion[i];
    const uint8_t d[]={
        0x05,0x20,0x09,usageMotion[i],0xa1,0x00,
        0x17,1,0,0,0x80,0x27,0xff,0xff,0xff,0x7f,
        0x55,0x0d,0x75,32,0x95,3,
        0x0a,x,4,0x0a,(uint8_t)(x+1),4,0x0a,(uint8_t)(x+2),4,0x81,2,0xc0};
    static_assert(sizeof(d)==sizeof(b),"sensor descriptor size");
    __builtin_memcpy(b,d,sizeof(d));
}

// Learn all 3 stationary gyro zero-rate biases while flat and motionless for >= 3.5 s.
struct TiltZeroKS {
    int32_t bias[3],start[3],rate[3];
    int64_t sum[3];
    uint32_t since,last,n;
    bool update(uint32_t now,const int32_t *a,const int32_t *g){
        if(now-last>180)n=0;
        if(n && now-last<40)return false;
        last=now;
        if(a[2]<-1025||a[2]>-975||a[0]<-75||a[0]>75||a[1]<-75||a[1]>75){
            n=0;return false;
        }
        for(int j=0;j<3;j++){
            int64_t da=(int64_t)a[j]-start[j],dg=(int64_t)g[j]-rate[j];
            if(g[j]<-3500||g[j]>3500||(n&&(da>14||da< -14||dg>650||dg< -650))){
                n=0;return false;
            }
        }
        if(!n){
            since=now;sum[0]=sum[1]=sum[2]=0;
            for(int j=0;j<3;j++){start[j]=a[j];rate[j]=g[j];}
        }
        for(int j=0;j<3;j++)sum[j]+=g[j];
        n++;
        if(now-since<3500||n<24)return false;
        for(int j=0;j<3;j++)bias[j]=(int32_t)(sum[j]/n);
        n=0;return true;
    }
    void apply(int32_t *g) const {
        for(int j=0;j<3;j++){
            int64_t v=(int64_t)g[j]-bias[j];
            if(v>=-2147483647LL&&v<=2147483647LL)g[j]=(int32_t)v;
        }
    }
};
