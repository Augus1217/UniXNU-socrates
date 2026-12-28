    // This board's sensor runs under the same work loop as the backlight.
    // Expose the physical service even before the QSH first sample arrives.
    // There is no invented lux reading or second ADSP session.
    IOService *alsService=nullptr;
    int32_t lastLuxPublished=-1;
    void publishAlsService() {
        unsigned mode=0;
        if (alsService || !PE_parse_boot_argn("als",&mode,sizeof mode) || mode!=2) return;
        IOService *s=OSTypeAlloc(IOService);
        if(!s) return;
        if(!s->init() || !s->setProperty("PrimaryUsagePage",0xff00ULL,32) ||
           !s->setProperty("PrimaryUsage",4ULL,32) ||
           !s->setProperty("Built-In",true) || !s->setProperty("Product","als") ||
           !s->setProperty("Transport","ADSP") || !s->attach(this)) {
            s->release();
            return;
        }
        s->setName("SocratesAmbientLight");
        s->registerService();
        __atomic_store_n(&alsService,s,__ATOMIC_RELEASE);
        setProperty("SocAlsPublished",true);
    }
    void refreshAlsService() {
        IOService *s=__atomic_load_n(&alsService,__ATOMIC_ACQUIRE);
        if(!s) return;
        const int32_t mlux=lightSample();
        if(mlux<0 || mlux==lastLuxPublished) return;
        if(s->setProperty("SocratesMilliLux",uint64_t(mlux),32) &&
           s->setProperty("CurrentLux",(uint64_t(mlux)+500u)/1000u,32)) lastLuxPublished=mlux;
    }
