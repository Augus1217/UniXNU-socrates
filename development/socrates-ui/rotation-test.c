#include "Rotation.h"
#include <assert.h>
#include <stdio.h>
static SocPose filter;
static unsigned readPose(uint32_t t,float x,float y,float z) {
    uint32_t frame[7]={1,t,1};
    float a[]={x,y,z};
    memcpy(frame+3,a,sizeof a);
    return socPosePush(&filter,frame,t+10);
}
int main(void){
    for(unsigned i=0;i<20;i++)assert(readPose(i*100,0,0,9.8f)==0);
    assert(!readPose(2000,0,9.8f,0));
    assert(!readPose(2100,0,9.8f,0));
    assert(readPose(2200,0,9.8f,0)==1);
    for(unsigned i=0;i<100;i++)assert(readPose(2300+i*100,i%2?6:-6,7,1)==1);
    assert(readPose(12300,9,0,0)==1);
    assert(readPose(12400,9,0,0)==1);
    assert(readPose(12500,9,0,0)==3);
    assert(readPose(12600,-20,0,0)==3);
    assert(readPose(12700,NAN,0,0)==3);
    assert(readPose(12800,-9,0,0)==3);
    assert(readPose(12900,-9,0,0)==3);
    assert(readPose(13000,-9,0,0)==4);
    assert(readPose(13100,0,-9,0)==4);
    assert(readPose(13400,0,-9,0)==4);
    uint32_t stale[7]={1,13400,1};
    assert(!socPosePush(&filter,stale,14000));
    assert(!readPose(15100,-9,0,0));
    assert(!readPose(15100,-9,0,0));
    assert(!readPose(15800,-9,0,0));
    assert(!socPosePush(&filter,NULL,15830));
    assert(!readPose(UINT32_MAX-150,0,9,0));
    assert(readPose(60,0,9,0)==1);
    puts("PASS flat, diagonal, portrait, left, right, shock, NaN, upside down, stale, duplicate, gap, sleep, time wrap");
}
