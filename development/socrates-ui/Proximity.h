// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <stdint.h>
static int socReceiver(int nativeReceiver,int external,int speaker,int stage,int dspSpeaker) {
    if(external)return 0;
    if(stage==10)return dspSpeaker==0;
    if(speaker)return 0;
    return nativeReceiver || (stage==10 && dspSpeaker==0);
}
typedef struct {uint32_t start; int pending;} SocNearFilter;
// Heartbeat measures driver liveness. A held QSH on-change sample need not repeat.
static int socNearDecision(SocNearFilter *s,uint32_t now,uint32_t stamp,int valid,int near,int receiver,int off,int owned) {
    if(!valid || now-stamp>650u || near!=1 || !receiver || (off && !owned)) {
        s->pending=0;
        return 0;
    }
    if(owned)return 1;
    if(!s->pending){s->pending=1;s->start=now;}
    return now-s->start>=100u;
}
