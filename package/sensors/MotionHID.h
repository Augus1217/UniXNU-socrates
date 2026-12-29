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
