    uint32_t prevTrace[2][12]={};
    uint32_t pickHead=0,pickRows[32][12]={};
    uint32_t lastPick[12]={};
    IOTimerEventSource *liftTimer=nullptr;
    static void liftFired(OSObject *owner,IOTimerEventSource *) {
        auto *self=static_cast<ShengBacklight *>(owner);
        uint32_t stamp=soc_lift_stamp();
        if(!stamp || !__atomic_load_n(&gDisplayBlanked,__ATOMIC_ACQUIRE) ||
           (&soc_voice_lease && soc_voice_lease()) || (uint32_t)sheng_als_now_ms()-stamp>=1450u)return;
        if(self->setProperty("SocLift",&stamp,sizeof stamp)){
            self->liftPublished=true;
            self->messageClients(0xe0000130u);
        }
    }
    bool liftPublished=false,callPublished=false;
    unsigned auxMask=0;
    void publishAux(bool off,unsigned first,unsigned end) {
        const char *const keys[]={"SocAccelerometer","SocGyroscope","SocMagnetometer","SocProximity","SocRearLight"};
        for(unsigned i=first;i<end;i++) {
            uint32_t frame[7];
            int valid=(off && i!=3)?0:soc_aux_read(i,frame);
            if(valid>0) {
                if(setProperty(keys[i],(void*)frame,sizeof frame)) auxMask|=1u<<i;
            } else if(valid==0 && (auxMask&(1u<<i))) {
                removeProperty(keys[i]);
                auxMask&=~(1u<<i);
            }
        }
    }
