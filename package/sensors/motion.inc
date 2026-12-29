/* Single writer on the ADSP worker. Screen callbacks only wake that worker. */
enum { Accel, Gyro, Mag, Prox, BackAls, NumAux };
static const char *const aux_names[NumAux]={"accel","gyro","mag","proximity","ambient_light_back"};
static QshSuid aux_suid[NumAux];
volatile int32_t soc_sns_aux[NumAux][6];
volatile uint32_t soc_aux_diag[NumAux][4]; /* starts, stops, rejected, last event */
static uint64_t retry_at[NumAux];
static unsigned tries[NumAux];
static uint32_t epoch[NumAux],sample[NumAux][7];
static uint32_t aux_pending;
extern void soc_motion_ready(unsigned);
static unsigned accelFast;
extern void soc_aux_wake(void);
void soc_aux_step(void);
int soc_aux_read(unsigned i,uint32_t *out);
void soc_aux_retry(void);
extern int soc_voice_lease(void) __attribute__((weak_import));
static int aux_call(void) {return &soc_voice_lease && soc_voice_lease();}
#include "Lift.h"
static SocLift lift;
static uint32_t liftStamp,farReady,liftCount;
uint32_t soc_lift_diag[5]; /* off samples, proximity clear, phase, count, last event */
uint32_t soc_lift_stamp(void);
uint32_t soc_lift_stamp(void) {
    return __atomic_load_n(&liftStamp,__ATOMIC_ACQUIRE);
}
#include "pickup.inc"
static unsigned aux_wanted(unsigned i) {
    return __atomic_load_n(&gAls.display_active,__ATOMIC_ACQUIRE) || i==Prox || (i==Accel && __atomic_load_n(&liftEnabled,__ATOMIC_ACQUIRE));
}
void soc_aux_retry(void) {
    static int last;
    int active=aux_call();
    if(__atomic_exchange_n(&last,active,__ATOMIC_ACQ_REL)!=active){soc_aux_wake();return;}
    if (__atomic_load_n(&aux_pending,__ATOMIC_ACQUIRE)) soc_aux_wake();
}
/* count, monotonic ms (mod 2^32), format, x/y/z or scalar, status */
static void aux_publish(unsigned i,unsigned fmt) {
    const volatile int32_t *v=soc_sns_aux[i];
    const uint32_t data[7]={(uint32_t)v[1],(uint32_t)now_ms(),fmt,
        (uint32_t)v[2],(uint32_t)v[3],(uint32_t)v[4],(uint32_t)v[5]};
    __atomic_add_fetch(&epoch[i],1u,__ATOMIC_SEQ_CST);
    for(unsigned j=0;j<7;j++) __atomic_store_n(&sample[i][j],data[j],__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&epoch[i],1u,__ATOMIC_SEQ_CST);
}
int soc_aux_read(unsigned i,uint32_t *out) {
    if (i>=NumAux || !out) return -1;
    unsigned e=__atomic_load_n(&epoch[i],__ATOMIC_SEQ_CST);
    if(e&1u) return -1;
    for(unsigned j=0;j<7;j++) out[j]=__atomic_load_n(&sample[i][j],__ATOMIC_SEQ_CST);
    if(e!=__atomic_load_n(&epoch[i],__ATOMIC_SEQ_CST)) return -1;
    if(!out[2] || !aux_wanted(i)) return 0;
    return i>=Prox || (uint32_t)now_ms()-out[1]<2000u;
}
static void aux_clear(void) {
    pickupClear();
    lift=(SocLift){0};farReady=0;
    __atomic_store_n(&liftStamp,0u,__ATOMIC_RELEASE);
    for(unsigned i=0;i<NumAux;i++) {
        aux_suid[i]=(QshSuid){0,0};
        retry_at[i]=0; tries[i]=0;
        for(unsigned j=0;j<6;j++) soc_sns_aux[i][j]=0;
        aux_publish(i,0);
    }
    __atomic_store_n(&aux_pending,0u,__ATOMIC_RELEASE);
}
void soc_aux_step(void) {
    if(!gAls.svc_up || !gAls.suid_req_sent) return;

    unsigned off=!__atomic_load_n(&gAls.display_active,__ATOMIC_ACQUIRE);
    if(!off || !__atomic_load_n(&liftEnabled,__ATOMIC_ACQUIRE) || aux_call()){
        lift=(SocLift){0};
        __atomic_store_n(&liftStamp,0u,__ATOMIC_RELEASE);
    }
    unsigned pending=pickupStep(off);
    if(burstUntil && (now_ms()>=burstUntil || !off || !farReady || aux_call()))endBurst();
    if(burstUntil)pending=1;
    uint8_t msg[160];
    for(unsigned i=0;i<NumAux;i++) {
        volatile int32_t *v=soc_sns_aux[i];
        const unsigned on=aux_wanted(i) && !(i==Accel && off && pickupAck && !burstUntil);
        int running=v[0]==3 || v[0]==4;
        int lookup=v[0]<=1;
        if(v[0]==-3 || (!on && !running) || (on && running && (i!=Accel || accelFast==!off))) continue;
        if(lookup && tries[i]>=4) continue;
        if(retry_at[i] && now_ms()<retry_at[i]) {pending=1;continue;}
        QshSuid id=aux_suid[i];
        if(!lookup && gAls.has_suid && qsh_suid_eq(id,gAls.als_suid)) {v[0]=-3;continue;}
        if(i==BackAls && !lookup && !gAls.has_suid) continue;
        size_t n;
        if(lookup) {
            n=qsh_pb_encode_suid_lookup(msg,sizeof msg,aux_names[i]);
            tries[i]++;
        } else if(!on) n=qsh_pb_encode_client_disable(msg,sizeof msg,id);
        else if(i>=Prox) n=qsh_pb_encode_on_change_enable(msg,sizeof msg,id);
        // SSC expects binary32 rates. Use 200 Hz gyro, 100 Hz lit accel, 50 Hz lit mag and 10 Hz otherwise.
        else n=qsh_pb_encode_sensor_cfg_ex(msg,sizeof msg,id,
                            i==Gyro ? 0x43480000u : (i==Accel && !off) ? 0x42c80000u : (i==Mag && !off) ? 0x42480000u : 0x41200000u,
                            QSH_CLIENT_PROC_SSC,QSH_DELIVERY_NO_WAKEUP);
        if(!n || send_pb(msg,n)!=0) {
            retry_at[i]=now_ms()+1000; pending=1;
            if(lookup) v[0]=-1;
            continue;
        }
        if(lookup) {v[0]=1;retry_at[i]=now_ms()+3000;pending=1;continue;}
        retry_at[i]=0;
        if(i==Accel){
            accelFast=on && !off;
            if(on && running)continue; /* preserve sequence across rate changes */
        }
        v[0]=on?3:5;
        soc_aux_diag[i][on?0:1]++;
        aux_publish(i,0);
    }
    __atomic_store_n(&aux_pending,pending,__ATOMIC_RELEASE);
}
static void aux_lookup(void) {soc_aux_step();}
/* Wire fields only. Never interpret an uncalibrated state as a blanking request. */
volatile uint32_t soc_prox_wire[6];
static int prox_fields(const QshEventParsed *ev,unsigned *xyz) {
    const unsigned n=ev->prox1031_len;
    soc_prox_wire[0]++;
    soc_prox_wire[1]=n;
    for(unsigned j=0;j<4;j++) {
        uint32_t w=0;
        for(unsigned k=0;k<4 && j*4+k<n;k++) w|=(uint32_t)ev->prox1031[j*4+k]<<(8*k);
        soc_prox_wire[j+2]=w;
    }
    if(n>sizeof ev->prox1031) return 0;
    qshpb_reader r;
    qshpb_reader_init(&r,ev->prox1031,n);
    uint32_t f=0,w=0,mask=0;
    int rc;
    while((rc=qshpb_next_field(&r,&f,&w))==QSHPB_OK) {
        if(!f) return 0;
        if(f>3 || (w!=QSHPB_WT_VARINT && w!=QSHPB_WT_I32)) {
            if(qshpb_skip(&r,w)!=QSHPB_OK) return 0;
            continue;
        }
        if(mask&(1u<<f)) return 0;
        mask|=1u<<f;
        if(w==QSHPB_WT_VARINT) {
            uint64_t v=0;
            if(qshpb_get_uint64(&r,w,&v)!=QSHPB_OK || v>0xffffffffu) return 0;
            xyz[f-1]=(unsigned)v;
        } else if(qshpb_get_fixed32(&r,w,&xyz[f-1])!=QSHPB_OK) return 0;
    }
    return rc==QSHPB_END && (mask&2u);
}
static int aux_receive(const QshEventParsed *ev) {
    if(pickupReceive(ev))return 1;
    for(unsigned i=0;i<NumAux;i++) {
        volatile int32_t *v=soc_sns_aux[i];
        if(ev->has_suid_resp && str_eq(ev->suid_data_type,aux_names[i])) {
            if(v[0]>=2 || v[0]==-3 || (!ev->found_suid.low && !ev->found_suid.high)) return 1;
            for(unsigned k=0;k<NumAux;k++)
                if(qsh_suid_eq(aux_suid[k],ev->found_suid)) {v[0]=-3;return 1;}
            aux_suid[i]=ev->found_suid; v[0]=2;retry_at[i]=0;
            soc_aux_step();
            return 1;
        }
        if(v[0]<2 || !qsh_suid_eq(ev->src_suid,aux_suid[i])) continue;
        if(gAls.has_suid && qsh_suid_eq(ev->src_suid,gAls.als_suid)) return 0;
        if(ev->ev_count) soc_aux_diag[i][3]=ev->ev_msg_ids[ev->ev_count>8?7:ev->ev_count-1];
        if((v[0]!=3 && v[0]!=4)||!aux_wanted(i)) return 1;
        unsigned fmt=1, xyz[3]={0};
        if(i==Prox && ev->prox1031_len) {
            if(!prox_fields(ev,xyz)) {soc_aux_diag[i][2]++;return 1;}
            fmt=4;
        } else if(i==Prox && ev->aux_enum_valid) {
            fmt=2; xyz[0]=ev->aux_enum;
        } else {
            unsigned count=i<Prox?3:1;
            if(!ev->has_sensor_data || ev->data_count<count) {
                if(ev->has_sensor_data || ev->error_code) soc_aux_diag[i][2]++;
                return 1;
            }
            for(unsigned j=0;j<count;j++) {
                xyz[j]=ev->data_bits[j];
                if((xyz[j]&0x7f800000u)==0x7f800000u) {soc_aux_diag[i][2]++;return 1;}
            }
            if(i==BackAls) {
                if(!qsh_f32_bits_to_millilux(xyz[0],&xyz[0])) {soc_aux_diag[i][2]++;return 1;}
                fmt=3;
            }
        }
        for(unsigned j=0;j<3;j++) v[2+j]=(int32_t)xyz[j];
        v[5]=(int32_t)ev->accuracy;
        v[1]=v[1]==0x7fffffff?1:v[1]+1;
        v[0]=4;
        aux_publish(i,fmt);
        if(i<=Mag && __atomic_load_n(&gAls.display_active,__ATOMIC_ACQUIRE))
            soc_motion_ready(i);
        if(i==Prox) {
            farReady=fmt==4 && xyz[0]==0;
            if(!farReady) {if(burstUntil){endBurst();soc_aux_wake();}__atomic_store_n(&liftStamp,0u,__ATOMIC_RELEASE);}
        }
        if(i==Accel) {
            uint32_t t=(uint32_t)now_ms();
            unsigned screen=__atomic_load_n(&gAls.display_active,__ATOMIC_ACQUIRE);
            if(!screen) __atomic_add_fetch(&soc_lift_diag[0],1u,__ATOMIC_RELAXED);
            if(!screen && pickupAck && (!burstUntil || now_ms()>=burstUntil))return 1;
            if(firstVector && !screen && farReady && !aux_call()){
                firstVector=0;
                lift=(SocLift){.last=t,.move=t,.phase=2};
            }
            if(screen || aux_call()) {
                lift=(SocLift){0};
                __atomic_store_n(&liftStamp,0u,__ATOMIC_RELEASE);
            } else if(liftPush(&lift,t,liftAxis(xyz[0]),liftAxis(xyz[1]),liftAxis(xyz[2]),farReady))
            {
                __atomic_store_n(&liftStamp,t,__ATOMIC_RELEASE);
                __atomic_store_n(&soc_lift_diag[3],++liftCount,__ATOMIC_RELAXED);
                __atomic_store_n(&soc_lift_diag[4],t,__ATOMIC_RELAXED);
                pickLog(0,0,NULL); // software detection marker
                soc_lift_signal();
            }
            __atomic_store_n(&soc_lift_diag[1],farReady,__ATOMIC_RELAXED);
            __atomic_store_n(&soc_lift_diag[2],lift.phase,__ATOMIC_RELAXED);
        }
        return 1;
    }
    return 0;
}
