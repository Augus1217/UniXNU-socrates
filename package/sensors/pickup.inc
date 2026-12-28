// SSC only gates raw samples. A gesture cannot signal SpringBoard directly.
static unsigned pickupAck,firstVector;
static uint64_t burstUntil;
static void endBurst(void){
    burstUntil=0;firstVector=0;lift=(SocLift){0};
}
static QshSuid pickupId;
static unsigned pickupAttempts,pickupRunning;
static uint64_t pickupRetry;
uint32_t soc_pickup[12]; // enabled, requests, resolved, starts, stops, events, msg, length, first word, time, errors, running
// Two banks: APSS/wakeup, then SSC/no-wakeup. Count transport ACKs separately.
uint32_t soc_pick_trace[2][12];
static uint32_t pendingPickup[4];
enum { pickupMode=1 };
// Single ADSP writer. Each slot is published last via its sequence number.
uint32_t soc_pick_log[32][12], soc_pick_seq;
static void pickLog(unsigned id,unsigned len,const uint8_t *payload) {
    uint32_t seq=__atomic_load_n(&soc_pick_seq,__ATOMIC_RELAXED)+1u;
    if(!seq)seq=1;
    uint32_t *r=soc_pick_log[(seq-1u)&31u];
    uint32_t a[7]={0};
    (void)soc_aux_read(Accel,a);
    uint32_t words[12]={seq,(uint32_t)now_ms(),soc_pickup[3],id,len,
        pickupRunning|(farReady<<1)|(lift.phase<<2)|((unsigned)aux_call()<<8),0,0,0,0,a[4],a[5]};
    for(unsigned k=0;k<len && k<16;k++)words[6+k/4]|=(uint32_t)payload[k]<<((k%4)*8);
    __atomic_store_n(r,0u,__ATOMIC_SEQ_CST);
    for(unsigned k=1;k<12;k++)__atomic_store_n(r+k,words[k],__ATOMIC_SEQ_CST);
    __atomic_store_n(r,seq,__ATOMIC_SEQ_CST);
    __atomic_store_n(&soc_pick_seq,seq,__ATOMIC_RELEASE);
}
static void pickupReply(uint16_t txn,uint32_t result){
    for(unsigned i=0;i<4;i++){
        if(pendingPickup[i]!=65536u+txn)continue;
        pendingPickup[i]=0;
        if(i==2 && pickupRunning){
            pickupAck=!result;
            soc_aux_wake();
        }
        uint32_t *d=soc_pick_trace[i/2];
        d[1+(i%2)]++;
        if(result){d[3]++;d[4]=result;}
        break;
    }
}
static unsigned liftEnabled=1;
extern void soc_lift_signal(void);
void soc_lift_enable(unsigned on);
void soc_lift_enable(unsigned on) {
    if(__atomic_exchange_n(&liftEnabled,on,__ATOMIC_ACQ_REL)==on)return;
    if(!on)__atomic_store_n(&liftStamp,0u,__ATOMIC_RELEASE);
    soc_aux_wake();
}
static void pickupClear(void) {
    pickupAck=0;endBurst();

    for(unsigned i=0;i<4;i++)pendingPickup[i]=0;
    for(unsigned i=0;i<2;i++)for(unsigned k=0;k<12;k++)soc_pick_trace[i][k]=0;
    pickupId=(QshSuid){0,0};
    pickupAttempts=pickupRunning=0;pickupRetry=0;
    for(unsigned j=0;j<12;j++)soc_pickup[j]=0;
}
static unsigned pickupStep(unsigned off) {
    unsigned desired=off && __atomic_load_n(&liftEnabled,__ATOMIC_ACQUIRE) && !aux_call();
    soc_pickup[0]=__atomic_load_n(&liftEnabled,__ATOMIC_ACQUIRE);
    if(!desired && !pickupRunning)return 0;
    if(!gAls.has_suid || pickupRetry>now_ms())return 1;
    uint8_t msg[160];
    size_t n;
    int lookup=!pickupId.low && !pickupId.high;
    if(lookup) {
        if(pickupAttempts>=3)return 0;
        n=qsh_pb_encode_suid_lookup(msg,sizeof msg,"pickup");
        soc_pickup[1]=++pickupAttempts;
    } else {
        if(qsh_suid_eq(pickupId,gAls.als_suid))return 0;
        for(unsigned i=0;i<NumAux;i++)if(qsh_suid_eq(pickupId,aux_suid[i]))return 0;
        if(pickupRunning==desired)return 0;

        n=qsh_pb_encode_client_req_ex(msg,sizeof msg,pickupId,
            desired?QSH_MSGID_STD_ON_CHANGE_CFG:QSH_MSGID_CLIENT_DISABLE_REQ,
            pickupMode?QSH_CLIENT_PROC_SSC:QSH_CLIENT_PROC_APSS,
            pickupMode?QSH_DELIVERY_NO_WAKEUP:QSH_DELIVERY_WAKEUP,NULL,0u);
    }
    if(!n || send_pb(msg,n)!=0){soc_pickup[10]++;pickupRetry=now_ms()+3000;return 1;}
    if(lookup){pickupRetry=now_ms()+3000;return 1;}
    pickupAck=0;endBurst();
    pendingPickup[2*pickupMode+(desired?0:1)]=65536u+gAls.txn;
    if(desired)soc_pick_trace[pickupMode][0]++;
    pickupRetry=0;soc_pickup[desired?3:4]++;
    soc_pickup[11]=pickupRunning=desired;
    return 0;
}
static int pickupReceive(const QshEventParsed *ev) {
    if(ev->has_suid_resp && str_eq(ev->suid_data_type,"pickup")){
        if(!pickupAttempts || soc_pickup[2] || (!ev->found_suid.low && !ev->found_suid.high))return 1;
        QshSuid id=ev->found_suid;
        if(qsh_suid_eq(id,gAls.als_suid) || (id.low==QSH_SUID_LOOKUP_LOW && id.high==QSH_SUID_LOOKUP_HIGH))return 1;
        for(unsigned i=0;i<NumAux;i++)if(qsh_suid_eq(id,aux_suid[i]))return 1;
        pickupId=id;pickupRetry=0;soc_pickup[2]=1;soc_aux_step();return 1;
    }
    if(!soc_pickup[2] || !qsh_suid_eq(ev->src_suid,pickupId))return 0;
    uint32_t *d=soc_pick_trace[pickupMode];
    for(unsigned i=0;i<ev->ev_count && i<8;i++)
        pickLog(ev->ev_msg_ids[i],ev->ev_plens[i],ev->ev_pay[i]);
    if(ev->error_code)d[11]=ev->error_code;
    if(!pickupRunning){
        d[6]+=ev->ev_count;
        d[9]=ev->last_msg_id;d[10]=(uint32_t)now_ms();
        return 1;
    }
    if(ev->error_code){pickupAck=0;endBurst();soc_aux_wake();}
    // Only the exact E16JN payload is a candidate. Never extend on repeats.
    static const uint8_t candidate[16]={10,12,0,0,128,63,0,0,0,0,0,0,0,0,16,3};
    if(pickupAck && !burstUntil && farReady && !aux_call() &&
       !__atomic_load_n(&gAls.display_active,__ATOMIC_ACQUIRE) &&
       __atomic_load_n(&liftEnabled,__ATOMIC_ACQUIRE) &&
       (!soc_lift_stamp() || (uint32_t)now_ms()-soc_lift_stamp()>1450u)){
        for(unsigned i=0;i<ev->ev_count && i<8;i++){
            if(ev->ev_msg_ids[i]!=1024 || ev->ev_plens[i]!=16)continue;
            unsigned k=0;
            while(k<16 && candidate[k]==ev->ev_pay[i][k])k++;
            if(k!=16)continue;
            burstUntil=now_ms()+1400;firstVector=1;
            soc_aux_step();
            break;
        }
    }
    d[5]+=ev->ev_count;
    if(ev->ev_count){d[7]=ev->last_msg_id;d[8]=(uint32_t)now_ms();}
    if(ev->error_code)soc_pickup[10]++;
    for(unsigned i=0;i<ev->ev_count && i<8;i++){
        uint32_t w=0;
        for(unsigned j=0;j<4 && j<ev->ev_plens[i];j++)w|=(uint32_t)ev->ev_pay[i][j]<<(8*j);
        soc_pickup[5]++;soc_pickup[6]=ev->ev_msg_ids[i];soc_pickup[7]=ev->ev_plens[i];
        soc_pickup[8]=w;soc_pickup[9]=(uint32_t)now_ms();
    }
    return 1;
}
