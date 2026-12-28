    // Only the narrow physical output seen on 24A446 is eligible. Preserve
    // the sub-nit value up to the work loop. Rounding first collapses all
    // positions to DBV 10/11 and loses the evidence that a drag occurred.
    static unsigned compressedMilliNits(int32_t fixed) {
        if(fixed < (2<<16) || fixed >= (3<<16)) return 0;
        unsigned n=(unsigned(fixed)*1000u+32768u)>>16;
        return n>=2466 && n<=2637 ? n : 0;
    }
    static unsigned correctedDbv(unsigned pos,unsigned mNits) {
        if(pos>65536 || !mNits) return 0;
        static const unsigned trace[]={2467,2478,2493,2513,2535,2560,2586,2611,2636};
        const unsigned i=pos==65536?7:pos/8192, t=pos-i*8192;
        unsigned expected=trace[i]+((trace[i+1]-trace[i])*t+4096)/8192;
        if(mNits>expected+3 || mNits+3<expected) return 0;
        unsigned lo=socSliderAnchor(i),hi=socSliderAnchor(i+1);
        return lo+((hi-lo)*t+4096)/8192;
    }
    // One atomic mailbox, separate from the hardware request. A slider
    // hint alone never programs the panel. Age is modulo 2^31 ms.
    uint64_t sliderHint=0,narrowDeadline=0;
    unsigned narrowEpoch=0,narrowNits=0,narrowRaw=0,assists=0,hintCount=0;
    // A single user change can generate multiple physical writes. Only
    // valid pairs arm this guard. It never manufactures a slider position.
    // Measured 817 ms pause between IDs 506 and 507; the release hint
    // arrived 76 ms later. Bound the drag window from the last good pair.
    enum : unsigned { DragGapMs=1200, ReleaseWaitMs=100, FirstWaitMs=48 };
    uint64_t pairedAt=0;
    unsigned pairedNits=0, skippedNarrow=0, rawTimeouts=0;
    void noteSlider(unsigned pos,uint64_t ms) {
        if(pos>65536 || __atomic_load_n(&gDisplayBlanked,__ATOMIC_ACQUIRE)) return;
        __atomic_add_fetch(&hintCount,1u,__ATOMIC_RELAXED);
        uint64_t e=__atomic_load_n(&gUiEpoch,__ATOMIC_ACQUIRE);
        __atomic_store_n(&sliderHint,(e<<48)|((ms&0x7fffffffu)<<17)|pos,__ATOMIC_RELEASE);
        request->setTimeoutMS(1);
    }
    void cancelNarrow() {
        narrowNits=0;
        pairedNits=0;
        __atomic_store_n(&sliderHint,0ull,__ATOMIC_RELEASE);
    }
    // Allow the original low-nit path outside an identified slider
    // sequence. During a drag, a second physical write must not replace
    // either the matched target awaiting DSI or the saved manual choice.
    bool pairNarrow(bool fresh,unsigned mNits,unsigned gen,uint64_t now,bool &nits,unsigned &input) {
        if(fresh) {
            narrowNits=mNits;
            if(!mNits) {cancelNarrow();return true;}
            if(narrowEpoch!=gen) pairedNits=0;
            narrowRaw=input; narrowEpoch=gen;
            // Release may carry only a slider hint (76 ms after ID 507).
            narrowDeadline=now+(pairedNits && now-pairedAt<=DragGapMs ? ReleaseWaitMs : FirstWaitMs);
        }
        if(!narrowNits || narrowEpoch!=gen) {narrowNits=0;return false;}
        const uint64_t h=__atomic_load_n(&sliderHint,__ATOMIC_ACQUIRE);
        const uint64_t age=(now-(h>>17))&0x7fffffffu;
        unsigned dbv=h && (h>>48)==(gen&0xffffu) && age<=80 ?
            correctedDbv(unsigned(h&0x1ffff),narrowNits) : 0;
        bool deliver=true;
        // The work loop can be delayed by a panel retry. Judge a hint
        // by its arrival time, not by the timer callback's lateness.
        if(dbv && now>=age && now-age<=narrowDeadline) {
            pairedAt=now; pairedNits=narrowNits;
            input=dbv; nits=false; ++assists;
        } else if(now<narrowDeadline) {
            request->setTimeoutMS(unsigned(narrowDeadline-now));
            return false;
        } else if(pairedNits && (narrowDeadline-pairedAt<=DragGapMs+ReleaseWaitMs || pairedNits==narrowNits)) {
            // Drop the unmatched tail, including exact idempotent replays
            // in this display epoch. Do not prolong the manual ALS hold.
            ++skippedNarrow;
            deliver=false;
        } else {
            ++rawTimeouts; pairedNits=0;
            input=narrowRaw; nits=true;
        }
        narrowNits=0;
        uint64_t used=h;
        __atomic_compare_exchange_n(&sliderHint,&used,0ull,false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED);
        return deliver;
    }
