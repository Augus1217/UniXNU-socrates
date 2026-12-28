/* All send/receive state belongs to the QRTR worker. Probe actual hardware.
 * No unbounded gyro or accelerometer stream while CoreMotion is not attached. */
enum { Accel, Gyro, Mag, Prox, BackAls, NumAux };
static const char *const aux_names[NumAux] = {
    "accel", "gyro", "mag", "proximity", "ambient_light_back"
};
static QshSuid aux_suid[NumAux];
static unsigned aux_packets[NumAux];
/* Five rows: state, samples, raw x/y/z, accuracy. States 1 lookup,
 * 2 discovered, 3 enabled, 4 sampling, 5 disable sent. */
volatile int32_t soc_sns_aux[NumAux][6];

static void aux_clear(void)
{
    for (unsigned i=0; i<NumAux; ++i) {
        aux_suid[i]=(QshSuid){0,0};
        aux_packets[i]=0;
        for (unsigned j=0;j<6;j++) soc_sns_aux[i][j]=0;
    }
}

static void aux_lookup(void)
{
    uint8_t msg[160];
    for (unsigned i=0; i<NumAux; ++i) {
        size_t n=qsh_pb_encode_suid_lookup(msg,sizeof msg,aux_names[i]);
        soc_sns_aux[i][0]=(n && send_pb(msg,n)==0) ? 1 : -1;
    }
}

static int aux_receive(const QshEventParsed *ev)
{
    uint8_t msg[128];
    for (unsigned i=0; i<NumAux; ++i) {
        volatile int32_t *v=soc_sns_aux[i];
        if (ev->has_suid_resp && str_eq(ev->suid_data_type,aux_names[i])) {
            if (!ev->found_suid.low && !ev->found_suid.high) return 1;
            if (v[0]>=2) return 1;
            aux_suid[i]=ev->found_suid;
            v[0]=2;
            if (i>=Prox) return 1;
            /* 0x41200000 = 10Hz, no kernel floating point. */
            size_t n=qsh_pb_encode_sensor_cfg_ex(msg,sizeof msg,aux_suid[i],
                        0x41200000u,QSH_CLIENT_PROC_SSC,QSH_DELIVERY_NO_WAKEUP);
            v[0]=(n && send_pb(msg,n)==0) ? 3 : -2;
            return 1;
        }
        if (i>=Prox || v[0]<3 || !ev->has_sensor_data ||
            !qsh_suid_eq(ev->src_suid,aux_suid[i])) continue;
        if (v[0]==5) return 1;
        if (v[1]<100 && ev->data_count>=3) {
            int valid=1;
            for (unsigned j=0;j<3;++j)
                if ((ev->data_bits[j]&0x7f800000u)==0x7f800000u) valid=0;
            if (valid) {
                for (unsigned j=0;j<3;++j) v[j+2]=(int32_t)ev->data_bits[j];
                v[5]=(int32_t)ev->accuracy;
                v[1]++;
                v[0]=4;
            }
        }
        if (++aux_packets[i]>=100 || !__atomic_load_n(&gAls.display_active,__ATOMIC_ACQUIRE)) {
            size_t n=qsh_pb_encode_client_disable(msg,sizeof msg,aux_suid[i]);
            if (n && send_pb(msg,n)==0) v[0]=5;
        }
        return 1;
    }
    return 0;
}
