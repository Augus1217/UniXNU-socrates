    bool callPublished=false;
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
