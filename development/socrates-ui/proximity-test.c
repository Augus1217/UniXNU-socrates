#include "Proximity.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    assert(socReceiver(0,0,0,10,0));
    assert(!socReceiver(0,0,0,0,0));
    assert(!socReceiver(0,1,0,10,0));
    assert(!socReceiver(0,0,1,10,0));
    assert(!socReceiver(1,0,0,10,1));
    assert(socReceiver(1,0,0,0,0));
    SocNearFilter f={0};
    assert(!socNearDecision(&f,10,10,1,1,1,0,0));
    assert(!socNearDecision(&f,60,10,1,0,1,0,0));
    assert(!socNearDecision(&f,140,100,1,1,1,0,0));
    assert(socNearDecision(&f,265,220,1,1,1,0,0));
    assert(socNearDecision(&f,9000,8900,1,1,1,1,1));
    assert(!socNearDecision(&f,9100,9050,1,0,1,1,1));
    assert(!socNearDecision(&f,9200,9150,1,1,0,1,1));
    assert(!socNearDecision(&f,9300,9250,1,1,1,1,0));
    assert(!socNearDecision(&f,9400,9350,0,1,1,0,1));
    assert(!socNearDecision(&f,9500,8700,1,1,1,1,1));
    assert(!socNearDecision(&f,9600,9590,1,2,1,0,1));
    assert(!socNearDecision(&f,UINT32_MAX-50,UINT32_MAX-60,1,1,1,0,0));
    assert(socNearDecision(&f,60,50,1,1,1,0,0));
    puts("PASS proximity debounce, sustained near, far, receiver loss, off, invalid, stale, wrap");
}
