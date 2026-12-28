#include "../../package/sensors/Lift.h"
#include <assert.h>
#include <stdio.h>
static int run(uint32_t t,int clear,int x,int y,int z,int gap) {
    SocLift s={0};int n=0;
    for(int i=0;i<10;i++,t+=100)n+=liftPush(&s,t,0,100,9800,1);
    t+=gap;
    for(int i=0;i<30;i++,t+=100)n+=liftPush(&s,t,x,y,z,clear);
    return n;
}
int main(void) {
    assert(liftAxis(0x411ccccd)==9800 && liftAxis(0xc11ccccd)==-9800);
    assert(run(0,1,800,7900,5500,0)==1);
    assert(run(UINT32_MAX-850,1,0,9700,0,0)==1);
    assert(run(0,0,0,9700,0,0)==0);
    assert(run(0,1,0,9700,0,550)==0);
    assert(run(0,1,0,-9700,0,0)==0);
    assert(run(0,1,0,7400,-6000,0)==0);
    assert(run(0,1,8200,5300,0,0)==0);
    assert(run(0,1,0,20000,0,0)==0);
    assert(run(0,1,0,0,9800,0)==0);
    assert(run(0,1,0,5050,8410,0)==1); // 31 degrees
    assert(run(0,1,0,4750,8570,0)==0); // 29 degrees
    assert(run(0,1,0,5700,10200,0)==0); // dynamic, below 30
    assert(run(0,1,0,9700,-920,0)==1);
    assert(run(0,0,0,5050,8410,0)==0);
    SocLift quick={0};
    for(unsigned t=0;t<200;t+=20)assert(!liftPush(&quick,t,100,130,9820,1));
    for(unsigned t=200;t<280;t+=20)assert(!liftPush(&quick,t,0,5200,8330,1));
    assert(liftPush(&quick,280,0,5200,8330,1));
    SocLift retry={0};
    for(unsigned t=0;t<3000;t+=20)
        assert(!liftPush(&retry,t,t>=500 && t<2700?8100:0,0,t>=500 && t<2700?5200:9800,1));
    for(unsigned t=3000;t<3080;t+=20)assert(!liftPush(&retry,t,0,9400,2300,1));
    assert(liftPush(&retry,3080,0,9400,2300,1));
    puts("PASS 29/31 degrees, magnitude, overshoot, quick pickup and re-arm");
    SocLift s={0};
    for(unsigned t=100;t<=3000;t+=100)assert(!liftPush(&s,t,0,9600,1000,1));
    for(unsigned t=3100;t<=4400;t+=100)assert(!liftPush(&s,t,0,0,9800,1));
    assert(!liftPush(&s,4500,0,9300,1900,1));
    assert(!liftPush(&s,4600,0,9300,1900,0));
    assert(!liftPush(&s,4800,0,9300,1900,1));
    s=(SocLift){0};
    for(unsigned t=100;t<=1200;t+=20)assert(!liftPush(&s,t,200,40,9800,1));
    assert(!liftPush(&s,1220,0,500,13200,1));
    assert(!liftPush(&s,1240,0,500,9800,1));
    assert(!liftPush(&s,1280,0,7500,6100,1));
    assert(!liftPush(&s,1340,0,7900,5900,1));
    assert(liftPush(&s,1360,0,7900,5900,1));
    // A brief vertical jolt cannot wake. Start a new dwell after it.
    for(unsigned dt=18;dt<=22;dt++){
        s=(SocLift){0};
        unsigned t=0;
        for(;t<600;t+=dt)assert(!liftPush(&s,t,0,50,9800,1));
        for(unsigned j=0;j<4;j++,t+=dt)assert(!liftPush(&s,t,0,9200,2600,1));
        assert(!liftPush(&s,t,8500,2000,4000,1));
        t+=dt;
        int hits=0;
        for(unsigned j=0;j<60;j++,t+=dt){
            if(liftPush(&s,t,0,9200,2600,1)){
                assert(j*dt>=80 && j*dt<80+dt);
                hits++;
            }
        }
        assert(hits==1);
    }
    puts("PASS 18-22 ms sampling: reject brief tilt, wake once after stable 80 ms");
    // Approximate E16JH's two 500 ms snapshots per second at 50 Hz.
    // Check a short cover, prolonged cover and a stale gesture independently.
    const int pickup[2][5][3]={
        {{-1290,140,9900},{9570,-470,11710},{-950,6010,11530},{-240,9670,2350},{150,9460,2370}},
        {{120,110,9820},{10800,220,4900},{-650,6080,6310},{-1060,9230,2000},{-490,9550,2650}}};
    for(int i=0;i<2;i++)for(int mode=0;mode<4;mode++){
        s=(SocLift){0};
        int hits=0;
        for(int t=0;t<3000;t+=20){
            const int *a=pickup[i][t<2500?t/500:4];
            int clear=!(t>=460 && t<(mode==1?660:mode==2?1100:0));
            if(mode==3 && t>=500 && t<2940)a=pickup[i][1];
            int hit=liftPush(&s,t,a[0],a[1],a[2],clear);
            if(hit)assert(clear && t>=1080);
            hits+=hit;
        }
        assert(hits==(mode<2));
    }
    puts("PASS E16JH sampled pickups, brief and sustained cover, stale pickup");
    puts("PASS lift, time wrap, covered, gap, upside down, flip, landscape, impact, resting");
}
