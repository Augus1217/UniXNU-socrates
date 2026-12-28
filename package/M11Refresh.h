// Socrates M11 42 02 0a only. The backlight work loop owns DSI0.
// The timing and post-switch batches below are checked against both board DTS files.
#pragma once

struct M11Refresh {
    enum Phase : unsigned {
        Wait=1, Baseline, Send120, Gamma120, Settle, Verify, Confirm, Active,
        Send60, Gamma60, Check60, Restored, Failed, Asleep, Watch
    };
    Phase phase=Wait;
    unsigned first=0, firstLine=0;
    unsigned before=0, after=0, current=0, beforeLine=0, afterLine=0;
    unsigned frames=0, elapsed=0, wraps=0, sync0=0, sync1=0, writes=0, rollbacks=0;
    int error=0, rc=0;
    unsigned retries=0, windows=0, lastLine=0, startFrame=0;
    unsigned long long start=0;
    bool pending=false, undo=false, disabled=false, ownSync=false, gammaDue=false;
    unsigned savedSync=0;
    Phase resume=Wait;
    unsigned reads=0, longestGap=0;
    unsigned long long lastRead=0;

    static bool is60(unsigned hz) {return hz>=55 && hz<=65;}
    static bool is120(unsigned hz) {return hz>=110 && hz<=130;}
    // DSI6G embedded mode. FF padding of long packets is excluded from the packet
    // word count. Only the final packet of each HS batch triggers an end marker.
    template<class IO> static int timing(IO &io, bool high) {
        const unsigned words[]={
            high ? 0x0015002fu : 0x0015022fu, 0x0015008b,
            0x40390006,0x52aa55f0,0xffff0008,
            0x0015036f,0x001510c0,0x0015316f,high ? 0x001520dfu : 0x001521dfu,
            0x40390006,0x52aa55f0,0xffff0208,
            0x001530cc,0x801501ce
        };
        return M11Panel::batch(io,words);
    }
    template<class IO> static int gamma(IO &io) {
        const unsigned words[]={0x40390006,0x52aa55f0,0xffff0208,0x801500cc};
        return M11Panel::batch(io,words);
    }
    static unsigned fastSync(unsigned cfg) {
        // Only external TE + counter enabled. 19.2 MHz / (vtotal * fps).
        // ABL may count 3200 active rows or include blanking. Preserve both flags.
        return cfg>=0x180062 && cfg<=0x180064 ? 0x180000 | ((cfg&0x7ffff)/2) : 0;
    }
    unsigned next(Phase p,unsigned ms) {phase=p; retries=0; return ms;}
    unsigned fail(int reason) {
        if (!error) error=reason;
        if (pending && !undo) {
            undo=true; gammaDue=false; windows=0;
            return next(Send60,40);
        }
        disabled=true;
        return next(Failed,0);
    }
    unsigned busy(int reason) {
        // Vary the interval to avoid repeatedly hitting the same busy part of a TE cycle.
        if (++retries>96) return fail(reason);
        return 3+(retries%7);
    }
    template<class IO> unsigned sample(IO &io, Phase p, unsigned delay=1) {
        startFrame=io.frame(); lastLine=io.line(); start=lastRead=io.usec(); wraps=reads=longestGap=0;
        return next(p,delay);
    }
    template<class IO> bool changeSync(IO &io,bool high) {
        sync1=io.sync();
        if (high) {
            if (ownSync && sync1==fastSync(savedSync)) return true;
            if (sync1!=sync0) return false;
            unsigned want=fastSync(sync0);
            if (!want) return sync1==0x180031 || sync1==0x180032;
            savedSync=sync0;
            ownSync=true;
            io.setSync(want);
            sync1=io.sync();
            return sync1==want;
        }
        if (!ownSync) return true;
        if (sync1==fastSync(savedSync)) io.setSync(savedSync);
        sync1=io.sync();
        if (sync1!=savedSync) return false;
        ownSync=false;
        return true;
    }
    template<class IO> unsigned tick(IO &io) {
        if (disabled) return 0;
        if (!io.awake()) {
            // Do not touch an unclocked panel. Never use a window spanning a blank.
            if (phase!=Asleep) {
                resume=undo ? (gammaDue ? Gamma60 :
                        (phase==Check60 || phase==Settle) ? Settle : Send60) :
                       pending ? (gammaDue ? Gamma120 : Settle) : Wait;
            }
            return next(Asleep,500);
        }
        if (phase==Asleep) {
            windows=0;
            return next(resume,300);
        }
        if (!io.live()) {
            if (phase==Wait && ++retries<480) return 250;
            if (phase==Wait) return fail(-10);
            if (phase==Watch || phase==Active) return next(Wait,250);
            return busy(-11);
        }
        if (phase==Wait) {
            sync0=sync1=io.sync();
            if (ownSync && sync0!=fastSync(savedSync)) ownSync=false;
            return sample(io,Baseline);
        }
        if (phase==Send120 || phase==Send60) {
            const bool high=phase==Send120;
            if (high && io.sync()!=sync0) return fail(-12);
            rc=timing(io,high);
            if (rc==1) return busy(-13);
            if (high && (rc==0 || rc==-3)) {++writes;pending=true;}
            if (!high && (rc==0 || rc==-3)) ++rollbacks;
            if (rc) {
                if (!high) changeSync(io,false);
                return fail(rc);
            }
            gammaDue=true;
            // Xiaomi's first timing switch waits a full old-mode vsync before auto gamma.
            return next(high ? Gamma120 : Gamma60,20);
        }
        if (phase==Gamma120 || phase==Gamma60) {
            bool high=phase==Gamma120;
            if (!high && !changeSync(io,false)) return fail(-14);
            rc=gamma(io);
            if (rc==1) return busy(-15);
            gammaDue=false;
            if (rc) return fail(rc);
            return next(Settle,300);
        }
        if (phase==Settle) {
            if (!undo && !changeSync(io,true)) return fail(-16);
            return sample(io,undo ? Check60 : Verify);
        }
        if (phase==Active) return sample(io,Watch,2000);
        const unsigned long long now=io.usec(), delta=now-start;
        if (now-lastRead>longestGap) longestGap=unsigned(now-lastRead);
        lastRead=now;
        ++reads;
        const unsigned line=io.line();
        if (line<lastLine/2u) ++wraps;
        lastLine=line;
        if (delta<360000) return 1;
        frames=io.frame()-startFrame;
        elapsed=delta>0xffffffffull ? 0xffffffffu : unsigned(delta);
        current=unsigned((1000000ull*frames+elapsed/2)/elapsed);
        const unsigned lineHz=unsigned((1000000ull*wraps+elapsed/2)/elapsed);
        if (phase==Watch) {
            // At idle only observe. Do not chase refresh changes made by other owners.
            sync1=io.sync();
            if (delta>4000000 || current>180) return next(Wait,300);
            return sample(io,Watch,2000);
        }
        // A scheduled sample can miss line wraps. Reject contradictory rates
        // only on densely sampled windows and avoid counting long scheduler stalls.
        const bool dense=longestGap<3200 && 2000ull*reads>=elapsed;
        const bool disagreement=dense && ((is60(current) && is120(lineHz)) ||
                                          (is120(current) && is60(lineHz)));
        if (delta>800000 || frames>128 || disagreement) {
            if (++windows<3) return sample(io,phase==Confirm ? Verify : phase);
            return fail(-17);
        }
        if (phase==Baseline) {
            before=current; beforeLine=lineHz;
            if (!first && (is60(before) || is120(before))) {first=before; firstLine=beforeLine;}
            if (is120(before)) {
                after=current; afterLine=lineHz;
                return next(Active,1000);
            }
            if (!is60(before)) {
                if (++windows<3) return sample(io,Baseline);
                return fail(-18);
            }
            if (!fastSync(sync0) && sync0!=0x180031 && sync0!=0x180032)
                return fail(-19);
            windows=0;
            return next(Send120,1);
        }
        if (phase==Check60) {
            pending=false; undo=false; disabled=true;
            if (!is60(current)) rc=-22;
            return next(is60(current) ? Restored : Failed,0);
        }
        after=current; afterLine=lineHz;
        if (!is120(current)) {
            if (++windows<3) return sample(io,Verify);
            return fail(-20);
        }
        if (phase==Verify) return sample(io,Confirm);
        pending=false; windows=0;
        return next(Active,1000);
    }
};
