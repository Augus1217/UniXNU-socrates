#include <cassert>
#include <cstdio>
#include <vector>
#include "M11Panel.h"
#include "M11Refresh.h"
using Rate=M11Refresh;
struct Fake {
    bool on=true, clocks=true, active=true, ignore=false, busy=false, stuck=false;
    bool flip=false, lateBusy=false, hangGamma=false, ignoreRollback=false;
    unsigned ctrl=0x1f5, cfg=0x180064, tickHz=60, lineRate=0, now=0, frame0=0, syncWrites=0;
    unsigned regs[128]={}, starts=0, irqClears=0, polls=0, wakes=0, busyChecks=0;
    std::vector<unsigned> fifo,times;
    std::vector<std::vector<unsigned>> tx;
    Fake() {
        regs[4/4]=ctrl; regs[0x84/4]=4; regs[0x11c/4]=0x3f;
        regs[0x4c/4]=16; regs[0x3c/4]=0x04000044; regs[0x110/4]=0x2e;
    }
    unsigned usec(){return now;}
    unsigned frame(){assert(awake());return frame0+unsigned(1ull*now*tickHz/1000000);}
    unsigned line(){assert(awake());return unsigned(1ull*now*(lineRate?lineRate:tickHz)*3200/1000000)%3200;}
    unsigned sync(){assert(awake());return cfg;}
    void setSync(unsigned v){assert(awake()); ++syncWrites;cfg=v;}
    bool awake(){return on;}
    bool live(){return awake() && active && clocks;}
    bool ready(){return awake() && clocks;}
    void delay(unsigned us){polls++; now+=us;}
    unsigned read(unsigned off){
        assert(awake() && clocks && off<sizeof regs && !(off%4));
        if (off==8 && (busy || (lateBusy && ++busyChecks==3))) return 1;
        return regs[off/4];
    }
    void write(unsigned off,unsigned v) {
        assert(awake() && off<sizeof regs && !(off%4));
        if(off==0x110){
            assert(v==0x2b);regs[off/4]&=~1u;++irqClears;return;
        }
        regs[off/4]=v;
        if(off==0x17c) fifo.push_back(v);
        if(off==0x1ec && v) fifo.clear();
        if(off==0x90) {
            assert(v==1 && regs[0x15c/4]==0x30006 && regs[0x3c/4]==0x10000044);
            assert(fifo.size()*4==regs[0x4c/4] && fifo.size()<=16);
            ++starts; times.push_back(now);tx.push_back(fifo);
            if (fifo.size()==14 && !ignore) {
                if(fifo[0]==0x0015002f) tickHz=120;
                else if(!ignoreRollback) tickHz=60;
            }
            if (!(stuck || (hangGamma && fifo.size()==4))) regs[0x110/4]|=1;
        }
    }
    void check() {
        assert(!regs[0x15c/4] && !regs[0x1ec/4] && fifo.empty());
        assert(regs[0x4c/4]==16 && regs[0x3c/4]==0x04000044 && regs[0x110/4]==0x2e);
    }
    unsigned step(Rate& r) {auto ms=r.tick(*this);now+=1000*ms;check();return ms;}
    void until(Rate& r,Rate::Phase p) {
        for (int i=0;i<6000 && r.phase!=p;i++) if(!step(r))break;
        if (r.phase!=p) std::fprintf(stderr,"wanted %d, state %d err %d tx %u now %u\n",p,r.phase,r.error,starts,now);
        assert(r.phase==p);
    }
};
int main(){
    {
        Fake f;
        for (int i=0;i<3;i++){
            if(i==2) assert(!Rate::gamma(f));
            else assert(!Rate::timing(f,i==1));
            for (unsigned word:f.tx.back()) std::printf("%08x ",word);
            std::puts("");f.check();
        }
        M11Panel panel;
        for (unsigned level=0;level<=4096;level++) {
            assert(!panel.send(f,level));f.check();
            unsigned v=level<8 ? 8 : level>2047 ? 2047 : level;
            assert(f.tx.back().size()==2 && f.tx.back()[0]==0xc0390003);
            assert(f.tx.back()[1]==(0xff000051u|(v&0xff00)|((v&255)<<16)));
        }
        panel.failed=true;assert(panel.send(f,3)==-9);
    }
    for(unsigned cfg:{0x180062,0x180063,0x180064,0x180031,0x180032}) {
        Rate r;Fake f;f.cfg=cfg;f.frame0=0xfffffff5;
        f.until(r,Rate::Active);
        assert(f.starts==2 && f.times[1]>=f.times[0]+16667);
        assert(Rate::is60(r.before) && Rate::is120(r.after) && Rate::is120(r.afterLine));
        assert(f.cfg==(cfg>=0x180062?Rate::fastSync(cfg):cfg));
        assert(!r.error && !r.rollbacks && r.writes==1);
        f.until(r,Rate::Watch);f.step(r);assert(Rate::is120(r.current));
        f.on=false; f.until(r,Rate::Asleep);f.step(r);f.on=true;
        f.until(r,Rate::Active);assert(f.starts==2 && Rate::is60(r.first) && Rate::is120(r.before));
        f.on=false;f.until(r,Rate::Asleep);f.on=true; f.tickHz=60;f.cfg=cfg;
        f.until(r,Rate::Active);assert(f.starts==4 && r.writes==2);
    }
    for (auto phase:{Rate::Baseline,Rate::Send120,Rate::Gamma120,Rate::Settle,Rate::Verify,Rate::Confirm,Rate::Active,Rate::Watch}) {
        Rate r;Fake f; f.until(r,phase); f.on=false; f.step(r);f.step(r); f.on=true;
        f.until(r,Rate::Active);assert(f.starts==2 && f.syncWrites==1 && !r.error);
    }
    for (auto phase:{Rate::Send60,Rate::Gamma60,Rate::Settle,Rate::Check60}) {
        Rate r;Fake f; f.ignore=true; f.until(r,Rate::Send60);f.until(r,phase);
        f.on=false;f.step(r);f.step(r);f.on=true;
        f.until(r,Rate::Restored);assert(f.starts==4 && f.syncWrites==2 && r.rollbacks==1);
    }
    {Rate r;Fake f;f.lineRate=60;f.until(r,Rate::Restored);assert(r.error==-17);}
    {Rate r;Fake f;f.tickHz=120;f.until(r,Rate::Active);assert(!f.starts && !f.syncWrites);}
    {Rate r;Fake f;f.tickHz=90;f.until(r,Rate::Failed);assert(!f.starts && !f.syncWrites);}
    {Rate r;Fake f;f.active=false;f.until(r,Rate::Failed);assert(!f.starts && !f.syncWrites);}
    {Rate r;Fake f;f.busy=true;f.until(r,Rate::Failed);assert(!f.starts && !f.syncWrites && r.error==-13);}
    {Rate r;Fake f;f.lateBusy=true;f.until(r,Rate::Active);assert(f.starts==2);}
    {Rate r;Fake f;f.cfg=0x80064;f.until(r,Rate::Failed);assert(!f.starts && !f.syncWrites);}
    {Rate r;Fake f;f.regs[4/4]=0;f.until(r,Rate::Failed);assert(!f.starts && r.error==-2);}
    {Rate r;Fake f;f.stuck=true;f.until(r,Rate::Failed);assert(f.starts==2 && !f.syncWrites && r.error==-3 && f.polls==1002);}
    {Rate r;Fake f;f.ignore=true;f.until(r,Rate::Restored);assert(f.starts==4 && f.cfg==0x180064 && r.rollbacks==1 && r.error==-20 && r.disabled);}
    {Rate r;Fake f;f.hangGamma=true;f.until(r,Rate::Send60);f.hangGamma=false;f.until(r,Rate::Restored);assert(r.error==-3);}
    {Rate r;Fake f;f.until(r,Rate::Gamma120);f.on=false;f.step(r);f.on=true;f.until(r,Rate::Active);assert(f.starts==2);}
    {Rate r;Fake f;f.until(r,Rate::Verify);f.on=false;f.step(r);f.on=true;f.until(r,Rate::Active);assert(f.starts==2);}
    {Rate r;Fake f;f.until(r,Rate::Send120);f.cfg=0x180060;f.until(r,Rate::Failed);assert(!f.starts);}
    {Rate r;Fake f;f.until(r,Rate::Settle);f.cfg=0x180060;f.until(r,Rate::Restored);assert(!f.syncWrites && f.cfg==0x180060);}
    {Rate r;Fake f;f.until(r,Rate::Verify);f.tickHz=90;f.ignoreRollback=true;f.until(r,Rate::Failed);assert(r.rollbacks==1 && r.disabled && f.cfg==0x180064);}
}
