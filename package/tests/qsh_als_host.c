/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host ASan/UBSan test for QcomQshPb.h, QcomQshAls.h, QcomQrtr service hook, and ShengAls.c. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "QcomQrtr.h"
#include "QcomQshAls.h"

static unsigned gChecks;
#define CHECK(v) do { \
    ++gChecks; \
    if (!(v)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #v); exit(1); } \
} while (0)

/* ---- Mock platform/QRTR shims for ShengAls.c ---- */
extern volatile int32_t native_als_stats[16];
extern int sheng_als_enabled(void);
extern void sheng_als_attach(void);
extern void sheng_als_notify_manual(int32_t nits_16_16);
extern void sheng_als_notify_display(int active);

static uint32_t gBootAls;
static uint64_t gNowMs;
static QcomQrtr gQrtr;
static uint8_t gLastTx[512];
static uint32_t gLastTxLen;
static unsigned gTxCount;
static unsigned gBlUpdates;
static int32_t gLastBlNits;

int PE_parse_boot_argn(const char *name, void *ptr, int max_arg)
{
    if (strcmp(name, "als") == 0 && max_arg == (int)sizeof(uint32_t)) {
        memcpy(ptr, &gBootAls, sizeof gBootAls);
        return 1;
    }
    return 0;
}

uint64_t sheng_als_now_ms(void) { return gNowMs; }

void sheng_backlight_set_als(int32_t nits_16_16)
{
    gBlUpdates++;
    gLastBlNits = nits_16_16;
}

static unsigned seen10,seen100;
static int hasRate(float);
static int mock_qrtr_send(void *ctx, const uint8_t *pkt, uint32_t len)
{
    (void)ctx;
    CHECK(len <= sizeof gLastTx);
    memcpy(gLastTx, pkt, len);
    gLastTxLen = len;
    if(hasRate(10))seen10++;
    if(hasRate(100))seen100++;
    gTxCount++;
    return 0;
}

int sheng_qrtr_register_port(uint32_t service, uint32_t instance, uint32_t port, QcomQrtrReceive receive, void *context)
{
    if (!service && !instance && port==0x4001u)
        return qcom_qrtr_add_client(&gQrtr,port,receive,context);
    return qcom_qrtr_add_service(&gQrtr, service, instance, port, receive, context);
}

int sheng_qrtr_send_data(uint32_t from_port, uint32_t node, uint32_t port, const uint8_t *data, uint32_t length)
{
    return qcom_qrtr_send_data(&gQrtr, from_port, node, port, data, length);
}

void sheng_qrtr_set_service_hook(QcomQrtrServiceEvent hook, void *context)
{
    qcom_qrtr_set_service_hook(&gQrtr, hook, context);
}

/* ---- Helpers to synthesize QRTR / QMI / protobuf packets from ADSP ---- */
static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t f32_bits(float f)
{
    union { float f; uint32_t u; } c;
    c.f = f;
    return c.u;
}

static void feed_ctrl(uint32_t type, uint32_t svc, uint32_t inst, uint32_t node, uint32_t port)
{
    uint8_t pkt[32 + 20];
    memset(pkt, 0, sizeof pkt);
    wr32(pkt + 0, 1u);
    wr32(pkt + 4, type);
    wr32(pkt + 8, node);
    wr32(pkt + 12, QCOM_QRTR_PORT_CTRL);
    wr32(pkt + 20, 20u);
    wr32(pkt + 24, 1u);
    wr32(pkt + 28, QCOM_QRTR_PORT_CTRL);
    wr32(pkt + 32, type);
    wr32(pkt + 36, svc);
    wr32(pkt + 40, inst);
    wr32(pkt + 44, node);
    wr32(pkt + 48, port);
    CHECK(qcom_qrtr_receive(&gQrtr, pkt, sizeof pkt) == 0);
}

static void feed_ind_pb(uint32_t src_node, uint32_t src_port, const uint8_t *pb, size_t pb_len)
{
    uint8_t qmi[256];
    uint16_t tlv2_len = (uint16_t)(2u + pb_len);
    uint16_t msg_len = (uint16_t)(3u + 8u + 3u + tlv2_len);
    qmi[0] = QSH_QMI_TYPE_IND;
    qsh_wr16(qmi + 1, 1u);
    qsh_wr16(qmi + 3, QSH_SNS_CLIENT_REPORT_IND);
    qsh_wr16(qmi + 5, msg_len);
    qmi[7] = 0x01u;
    qsh_wr16(qmi + 8, 8u);
    wr32(qmi + 10, 0x11223344u);
    wr32(qmi + 14, 0x55667788u);
    qmi[18] = 0x02u;
    qsh_wr16(qmi + 19, tlv2_len);
    qsh_wr16(qmi + 21, (uint16_t)pb_len);
    memcpy(qmi + 23, pb, pb_len);

    uint32_t qlen = (uint32_t)(7u + msg_len);
    uint32_t padded = (qlen + 3u) & ~3u;
    uint8_t pkt[32 + 256];
    memset(pkt, 0, 32 + padded);
    wr32(pkt + 0, 1u);
    wr32(pkt + 4, QCOM_QRTR_DATA);
    wr32(pkt + 8, src_node);
    wr32(pkt + 12, src_port);
    wr32(pkt + 20, qlen);
    wr32(pkt + 24, 1u);
    wr32(pkt + 28, 0x4001u);
    memcpy(pkt + 32, qmi, qlen);
    CHECK(qcom_qrtr_receive(&gQrtr, pkt, 32u + padded) == 0);
}

static size_t build_suid_event_pb(uint8_t *out, size_t cap, const char *dt, QshSuid found)
{
    uint8_t inner[64];
    qshpb_writer iw;
    size_t sm = 0;
    qshpb_writer_init(&iw, inner, sizeof inner);
    qshpb_put_bytes(&iw, 1u, (const uint8_t *)dt, strlen(dt));
    qshpb_submsg_begin(&iw, 2u, &sm);
    qshpb_put_fixed64(&iw, 1u, found.low);
    qshpb_put_fixed64(&iw, 2u, found.high);
    qshpb_submsg_end(&iw, sm);
    CHECK(iw.err == QSHPB_OK);

    qshpb_writer w;
    size_t m1 = 0, m2 = 0;
    qshpb_writer_init(&w, out, cap);
    qshpb_submsg_begin(&w, 1u, &m1);
    qshpb_put_fixed64(&w, 1u, QSH_SUID_LOOKUP_LOW);
    qshpb_put_fixed64(&w, 2u, QSH_SUID_LOOKUP_HIGH);
    qshpb_submsg_end(&w, m1);
    qshpb_submsg_begin(&w, 2u, &m2);
    qshpb_put_fixed32(&w, 1u, QSH_MSGID_SUID_EVENT);
    qshpb_put_bytes(&w, 3u, inner, iw.pos);
    qshpb_submsg_end(&w, m2);
    CHECK(w.err == QSHPB_OK);
    return w.pos;
}

static size_t build_als_event_pb(uint8_t *out, size_t cap, QshSuid src, uint32_t lux_bits, int packed)
{
    uint8_t inner[32];
    qshpb_writer iw;
    qshpb_writer_init(&iw, inner, sizeof inner);
    if (packed) {
        uint8_t fp[4];
        wr32(fp, lux_bits);
        qshpb_put_bytes(&iw, 1u, fp, 4u);
    } else {
        qshpb_put_fixed32(&iw, 1u, lux_bits);
    }
    qshpb_put_uint64(&iw, 2u, 3u);
    CHECK(iw.err == QSHPB_OK);

    qshpb_writer w;
    size_t m1 = 0, m2 = 0;
    qshpb_writer_init(&w, out, cap);
    qshpb_submsg_begin(&w, 1u, &m1);
    qshpb_put_fixed64(&w, 1u, src.low);
    qshpb_put_fixed64(&w, 2u, src.high);
    qshpb_submsg_end(&w, m1);
    qshpb_submsg_begin(&w, 2u, &m2);
    qshpb_put_fixed32(&w, 1u, QSH_MSGID_STD_SENSOR_EVENT);
    qshpb_put_bytes(&w, 3u, inner, iw.pos);
    qshpb_submsg_end(&w, m2);
    CHECK(w.err == QSHPB_OK);
    return w.pos;
}

static uint32_t decode_last_tx_msgid(void)
{
    CHECK(gLastTxLen > 32u + 12u);
    const uint8_t *qmi = gLastTx + 32u;
    CHECK(qmi[0] == QSH_QMI_TYPE_REQ);
    CHECK(qsh_rd16(qmi + 3) == QSH_SNS_CLIENT_REQ_MSG);
    uint16_t pb_len = qsh_rd16(qmi + 10);
    const uint8_t *pb = qmi + 12u;
    qshpb_reader r;
    qshpb_reader_init(&r, pb, pb_len);
    uint32_t f = 0, w = 0, msg_id = 0;
    while (qshpb_next_field(&r, &f, &w) == QSHPB_OK) {
        if (f == 2u) {
            CHECK(w == QSHPB_WT_I32);
            CHECK(qshpb_get_fixed32(&r, w, &msg_id) == QSHPB_OK);
        } else {
            CHECK(qshpb_skip(&r, w) == QSHPB_OK);
        }
    }
    return msg_id;
}

static void test_pb_edge_cases(void)
{
    /* Reject deprecated group, bad wire, overflow varint, truncated len */
    uint8_t bad_group[] = { (1u << 3) | QSHPB_WT_SGROUP };
    qshpb_reader r;
    uint32_t f = 0, w = 0;
    qshpb_reader_init(&r, bad_group, sizeof bad_group);
    CHECK(qshpb_next_field(&r, &f, &w) == QSHPB_E_GROUP && r.pos == 0u);

    uint8_t bad_wire[] = { (1u << 3) | 6u };
    qshpb_reader_init(&r, bad_wire, sizeof bad_wire);
    CHECK(qshpb_next_field(&r, &f, &w) == QSHPB_E_BADWIRE && r.pos == 0u);

    uint8_t overflow_varint[] = {0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x02};
    uint64_t out = 0;
    qshpb_reader_init(&r, overflow_varint, sizeof overflow_varint);
    CHECK(qshpb_read_varint(&r, &out) == QSHPB_E_OVERFLOW && r.pos == 0u);

    uint8_t trunc_bytes[] = { 0x05, 0x01, 0x02 };
    const uint8_t *d = NULL;
    size_t dn = 0;
    qshpb_reader_init(&r, trunc_bytes, sizeof trunc_bytes);
    CHECK(qshpb_read_bytes(&r, &d, &dn) == QSHPB_E_LEN && r.pos == 0u);
}

static void test_f32_to_millilux(void)
{
    uint32_t mlux = 0;
    CHECK(qsh_f32_bits_to_millilux(f32_bits(0.0f), &mlux) && mlux == 0u);
    CHECK(qsh_f32_bits_to_millilux(f32_bits(-0.0f), &mlux) && mlux == 0u);
    CHECK(qsh_f32_bits_to_millilux(f32_bits(0.5f), &mlux) && mlux == 500u);
    CHECK(qsh_f32_bits_to_millilux(f32_bits(1.0f), &mlux) && mlux == 1000u);
    CHECK(qsh_f32_bits_to_millilux(f32_bits(10.0f), &mlux) && mlux == 10000u);
    CHECK(qsh_f32_bits_to_millilux(f32_bits(140.5f), &mlux) && mlux == 140500u);
    CHECK(qsh_f32_bits_to_millilux(f32_bits(100000.0f), &mlux) && mlux == 100000000u);
    CHECK(qsh_f32_bits_to_millilux(f32_bits(200000.0f), &mlux) && mlux == SHENG_ALS_MAX_MILLILUX);
    CHECK(!qsh_f32_bits_to_millilux(f32_bits(-1.0f), &mlux));
    CHECK(!qsh_f32_bits_to_millilux(0x7FC00000u, &mlux)); /* NaN */
    CHECK(!qsh_f32_bits_to_millilux(0x7F800000u, &mlux)); /* +Inf */
}

static void test_controller_behavior(void)
{
    ShengAlsController c;
    sheng_als_ctrl_init(&c);
    /* Curve monotonicity */
    uint32_t prev = 0;
    const uint32_t pts[] = {0u, 1000u, 10000u, 50000u, 150000u, 500000u, 2000000u, 10000000u, 50000000u};
    for (unsigned i = 0; i < sizeof(pts)/sizeof(pts[0]); ++i) {
        uint32_t y = sheng_als_curve_mnits(pts[i]);
        CHECK(y >= prev && y >= SHENG_ALS_MIN_MILLINITS && y <= 500000u);
        prev = y;
    }
    int32_t out = 0;
    CHECK(sheng_als_ctrl_sample(&c, 150000u, 1000u, &out));
    CHECK(out == (int32_t)((140000ull << 16) / 1000u));

    /* Tiny lux jitter suppressed by hysteresis */
    CHECK(!sheng_als_ctrl_sample(&c, 155000u, 2000u, &out));

    /* Brightening converges faster than dimming */
    ShengAlsController up, dn;
    sheng_als_ctrl_init(&up);
    sheng_als_ctrl_init(&dn);
    CHECK(sheng_als_ctrl_sample(&up, 0u, 0u, &out));
    CHECK(sheng_als_ctrl_sample(&dn, 10000000u, 0u, &out));
    (void)sheng_als_ctrl_sample(&up, 10000000u, 1000u, &out);
    (void)sheng_als_ctrl_sample(&dn, 0u, 1000u, &out);
    const uint32_t up_step = up.smoothed_mnits - SHENG_ALS_MIN_MILLINITS;
    const uint32_t dn_step = 500000u - dn.smoothed_mnits;
    CHECK(up_step > dn_step * 3u);

    /* Manual override pauses updates for 5 minutes */
    sheng_als_ctrl_manual(&c, 250 << 16, 10000u);
    CHECK(!sheng_als_ctrl_sample(&c, 10000000u, 20000u, &out));
    CHECK(sheng_als_ctrl_sample(&c, 10000000u, 10000u + SHENG_ALS_OVERRIDE_PAUSE_MS + 1u, &out));
}

static void test_lifecycle(void)
{
    const QshSuid als = {0x1122334455667788ULL, 0x99AABBCCDDEEFF00ULL};
    uint8_t pb[160];

    /* Front ALS plus accel, gyro, mag, proximity and rear ALS. */
    const unsigned lookups = 6u;

    /* als=0: completely inert */
    gBootAls = 0u; gTxCount = 0; gBlUpdates = 0;
    qcom_qrtr_init(&gQrtr, 1u, mock_qrtr_send, NULL);
    sheng_als_attach();
    CHECK(!sheng_als_enabled() && gQrtr.local_count == 0u && gQrtr.service_hook == NULL);
    feed_ctrl(QCOM_QRTR_NEW_SERVER, QSH_SNS_CLIENT_SVC_ID, 1u, 5u, 0x10u);
    CHECK(gTxCount == 0u && gBlUpdates == 0u);

    /* als=1: observe-only never writes backlight */
    gBootAls = 1u; gTxCount = 0; gBlUpdates = 0; gNowMs = 1000u;
    qcom_qrtr_init(&gQrtr, 1u, mock_qrtr_send, NULL);
    sheng_als_attach();
    CHECK(sheng_als_enabled());
    feed_ctrl(QCOM_QRTR_NEW_SERVER, QSH_SNS_CLIENT_SVC_ID, 1u, 5u, 0x10u);
    CHECK(gTxCount == lookups && decode_last_tx_msgid() == QSH_MSGID_SUID_REQ);
    size_t n = build_suid_event_pb(pb, sizeof pb, "ambient_light", als);
    feed_ind_pb(5u, 0x10u, pb, n);
    CHECK(gTxCount == lookups + 1u && decode_last_tx_msgid() == QSH_MSGID_STD_ON_CHANGE_CFG);
    n = build_als_event_pb(pb, sizeof pb, als, f32_bits(150.0f), 1);
    feed_ind_pb(5u, 0x10u, pb, n);
    CHECK(native_als_stats[6] == 1 && native_als_stats[8] == 150000 && native_als_stats[10] == 140);
    CHECK(gBlUpdates == 0u);

    /* als=2: closed-loop writes backlight, display-off disables on ADSP thread, BYE resets */
    gBootAls = 2u; gTxCount = 0; gBlUpdates = 0; gLastBlNits = 0; gNowMs = 1000u;
    qcom_qrtr_init(&gQrtr, 1u, mock_qrtr_send, NULL);
    sheng_als_attach();
    feed_ctrl(QCOM_QRTR_NEW_SERVER, QSH_SNS_CLIENT_SVC_ID, 1u, 5u, 0x10u);
    n = build_suid_event_pb(pb, sizeof pb, "ambient_light", als);
    feed_ind_pb(5u, 0x10u, pb, n);
    n = build_als_event_pb(pb, sizeof pb, als, f32_bits(500.0f), 0); /* unpacked */
    feed_ind_pb(5u, 0x10u, pb, n);
    CHECK(gBlUpdates == 1u && gLastBlNits == (int32_t)((240000ull << 16) / 1000u));

    /* Display off suppresses backlight updates without tearing down NO_WAKEUP stream */
    sheng_als_notify_display(0);
    n = build_als_event_pb(pb, sizeof pb, als, f32_bits(10.0f), 1);
    feed_ind_pb(5u, 0x10u, pb, n);
    CHECK(gTxCount == lookups + 1u && native_als_stats[12] == 1 && gBlUpdates == 1u);

    /* Duplicate NEW_SERVER for the same node:port must not restart the stream */
    feed_ctrl(QCOM_QRTR_NEW_SERVER, QSH_SNS_CLIENT_SVC_ID, 1u, 5u, 0x10u);
    CHECK(gTxCount == lookups + 1u && native_als_stats[1] == 6);

    /* NaN sample increments parse errors; display-on resumes updates immediately */
    sheng_als_notify_display(1);
    n = build_als_event_pb(pb, sizeof pb, als, 0x7FC00000u, 1);
    feed_ind_pb(5u, 0x10u, pb, n);
    CHECK(native_als_stats[5] == 1);
    n = build_als_event_pb(pb, sizeof pb, als, f32_bits(10000.0f), 1);
    feed_ind_pb(5u, 0x10u, pb, n);
    CHECK(gBlUpdates == 2u && gLastBlNits > (int32_t)((240000ull << 16) / 1000u));

    /* DEL_SERVER resets stage cleanly */
    feed_ctrl(QCOM_QRTR_DEL_SERVER, QSH_SNS_CLIENT_SVC_ID, 1u, 5u, 0x10u);
    CHECK(native_als_stats[1] == 1 && native_als_stats[2] == -1);

    /* SUID_EVENT arriving while display is off must still enable ON_CHANGE_CFG (NO_WAKEUP) */
    gBootAls = 2u; gTxCount = 0; gBlUpdates = 0; gLastBlNits = 0; gNowMs = 1000u;
    qcom_qrtr_init(&gQrtr, 1u, mock_qrtr_send, NULL);
    sheng_als_attach();
    sheng_als_notify_display(0);
    feed_ctrl(QCOM_QRTR_NEW_SERVER, QSH_SNS_CLIENT_SVC_ID, 1u, 5u, 0x10u);
    CHECK(gTxCount == 3u && decode_last_tx_msgid() == QSH_MSGID_SUID_REQ);
    n = build_suid_event_pb(pb, sizeof pb, "ambient_light", als);
    feed_ind_pb(5u, 0x10u, pb, n);
    CHECK(gTxCount == 5u && decode_last_tx_msgid() == QSH_MSGID_SUID_REQ && native_als_stats[1] == 5);
    const int32_t sup_before = native_als_stats[12];
    n = build_als_event_pb(pb, sizeof pb, als, f32_bits(150.0f), 1);
    feed_ind_pb(5u, 0x10u, pb, n);
    CHECK(native_als_stats[12] == sup_before + 1 && gBlUpdates == 0u);
    sheng_als_notify_display(1);
    n = build_als_event_pb(pb, sizeof pb, als, f32_bits(150.0f), 1);
    feed_ind_pb(5u, 0x10u, pb, n);
    CHECK(gBlUpdates == 1u && gLastBlNits == (int32_t)((140000ull << 16) / 1000u));
}

static size_t vector_event(uint8_t *out, size_t cap, QshSuid src, uint32_t lux_bits, int packed)
{
    uint8_t inner[32];
    qshpb_writer iw;
    qshpb_writer_init(&iw, inner, sizeof inner);
    if (packed) {
        uint8_t fp[4];
        wr32(fp, lux_bits);
        qshpb_put_bytes(&iw, 1u, fp, 4u);
    } else {
        qshpb_put_fixed32(&iw, 1u, lux_bits);
        qshpb_put_fixed32(&iw, 1u, f32_bits(-2.0f));
        qshpb_put_fixed32(&iw, 1u, f32_bits(9.8f));
    }
    qshpb_put_uint64(&iw, 2u, 3u);
    CHECK(iw.err == QSHPB_OK);

    qshpb_writer w;
    size_t m1 = 0, m2 = 0;
    qshpb_writer_init(&w, out, cap);
    qshpb_submsg_begin(&w, 1u, &m1);
    qshpb_put_fixed64(&w, 1u, src.low);
    qshpb_put_fixed64(&w, 2u, src.high);
    qshpb_submsg_end(&w, m1);
    qshpb_submsg_begin(&w, 2u, &m2);
    qshpb_put_fixed32(&w, 1u, QSH_MSGID_STD_SENSOR_EVENT);
    qshpb_put_bytes(&w, 3u, inner, iw.pos);
    qshpb_submsg_end(&w, m2);
    CHECK(w.err == QSHPB_OK);
    return w.pos;
}static size_t prox_event(uint8_t *out, size_t cap, QshSuid src, uint32_t lux_bits, int packed)
{
    uint8_t inner[32];
    qshpb_writer iw;
    qshpb_writer_init(&iw, inner, sizeof inner);
    if (packed) {
        uint8_t fp[4];
        wr32(fp, lux_bits);
        qshpb_put_bytes(&iw, 1u, fp, 4u);
    } else {
        qshpb_put_uint64(&iw, 1u, lux_bits);
    }
    qshpb_put_uint64(&iw, 2u, 3u);
    CHECK(iw.err == QSHPB_OK);

    qshpb_writer w;
    size_t m1 = 0, m2 = 0;
    qshpb_writer_init(&w, out, cap);
    qshpb_submsg_begin(&w, 1u, &m1);
    qshpb_put_fixed64(&w, 1u, src.low);
    qshpb_put_fixed64(&w, 2u, src.high);
    qshpb_submsg_end(&w, m1);
    qshpb_submsg_begin(&w, 2u, &m2);
    qshpb_put_fixed32(&w, 1u, QSH_MSGID_STD_SENSOR_EVENT);
    qshpb_put_bytes(&w, 3u, inner, iw.pos);
    qshpb_submsg_end(&w, m2);
    CHECK(w.err == QSHPB_OK);
    return w.pos;
}static size_t wire_event(uint8_t *out, size_t cap, QshSuid src, uint32_t lux_bits, int packed)
{
    uint8_t inner[32];
    qshpb_writer iw;
    qshpb_writer_init(&iw, inner, sizeof inner);
    if (packed) {
        uint8_t fp[4];
        wr32(fp, lux_bits);
        qshpb_put_bytes(&iw, 1u, fp, 4u);
    } else {
        qshpb_put_uint64(&iw, 1u, lux_bits);
    }
    qshpb_put_uint64(&iw, 2u, 3u);
    CHECK(iw.err == QSHPB_OK);

    qshpb_writer w;
    size_t m1 = 0, m2 = 0;
    qshpb_writer_init(&w, out, cap);
    qshpb_submsg_begin(&w, 1u, &m1);
    qshpb_put_fixed64(&w, 1u, src.low);
    qshpb_put_fixed64(&w, 2u, src.high);
    qshpb_submsg_end(&w, m1);
    qshpb_submsg_begin(&w, 2u, &m2);
    qshpb_put_fixed32(&w, 1u, 1031u);
    qshpb_put_bytes(&w, 3u, inner, iw.pos);
    qshpb_submsg_end(&w, m2);
    CHECK(w.err == QSHPB_OK);
    return w.pos;
}static size_t invalid_prox(uint8_t *out, size_t cap, QshSuid src, uint32_t lux_bits, int packed)
{
    uint8_t inner[32];
    qshpb_writer iw;
    qshpb_writer_init(&iw, inner, sizeof inner);
    if (packed) {
        uint8_t fp[4];
        wr32(fp, lux_bits);
        qshpb_put_bytes(&iw, 1u, fp, 4u);
    } else {

        if(lux_bits==1) {qshpb_put_uint64(&iw,1u,1); qshpb_put_uint64(&iw,1u,0);}
        if(lux_bits==2) qshpb_put_uint64(&iw,1u,0x100000000ull);
        if(lux_bits==3) {qshpb_put_uint64(&iw,1u,1); iw.pos=1;}

    }
    qshpb_put_uint64(&iw, 2u, 3u);
    CHECK(iw.err == QSHPB_OK);

    qshpb_writer w;
    size_t m1 = 0, m2 = 0;
    qshpb_writer_init(&w, out, cap);
    qshpb_submsg_begin(&w, 1u, &m1);
    qshpb_put_fixed64(&w, 1u, src.low);
    qshpb_put_fixed64(&w, 2u, src.high);
    qshpb_submsg_end(&w, m1);
    qshpb_submsg_begin(&w, 2u, &m2);
    qshpb_put_fixed32(&w, 1u, 1031u);
    qshpb_put_bytes(&w, 3u, inner, iw.pos);
    qshpb_submsg_end(&w, m2);
    CHECK(w.err == QSHPB_OK);
    return w.pos;
}

static size_t raised_event(uint8_t *out, size_t cap, QshSuid src, uint32_t lux_bits, int packed)
{
    uint8_t inner[32];
    qshpb_writer iw;
    qshpb_writer_init(&iw, inner, sizeof inner);
    if (packed) {
        uint8_t fp[4];
        wr32(fp, lux_bits);
        qshpb_put_bytes(&iw, 1u, fp, 4u);
    } else {
        qshpb_put_fixed32(&iw, 1u, lux_bits);
        qshpb_put_fixed32(&iw, 1u, f32_bits(8.0f));
        qshpb_put_fixed32(&iw, 1u, f32_bits(5.5f));
    }
    qshpb_put_uint64(&iw, 2u, 3u);
    CHECK(iw.err == QSHPB_OK);

    qshpb_writer w;
    size_t m1 = 0, m2 = 0;
    qshpb_writer_init(&w, out, cap);
    qshpb_submsg_begin(&w, 1u, &m1);
    qshpb_put_fixed64(&w, 1u, src.low);
    qshpb_put_fixed64(&w, 2u, src.high);
    qshpb_submsg_end(&w, m1);
    qshpb_submsg_begin(&w, 2u, &m2);
    qshpb_put_fixed32(&w, 1u, QSH_MSGID_STD_SENSOR_EVENT);
    qshpb_put_bytes(&w, 3u, inner, iw.pos);
    qshpb_submsg_end(&w, m2);
    CHECK(w.err == QSHPB_OK);
    return w.pos;
}

static void pickup_ack(uint16_t txn,uint16_t result,uint16_t error) {
    uint8_t pkt[48]={0};
    wr32(pkt,1);wr32(pkt+4,QCOM_QRTR_DATA);
    wr32(pkt+8,5);wr32(pkt+12,18);
    wr32(pkt+20,14);wr32(pkt+24,1);wr32(pkt+28,0x4001);
    uint8_t *q=pkt+32;q[0]=QSH_QMI_TYPE_RESP;
    qsh_wr16(q+1,txn);qsh_wr16(q+3,QSH_SNS_CLIENT_REQ_MSG);qsh_wr16(q+5,7);
    q[7]=2;qsh_wr16(q+8,4);qsh_wr16(q+10,result);qsh_wr16(q+12,error);
    CHECK(qcom_qrtr_receive(&gQrtr,pkt,sizeof pkt)==0);
}

extern volatile int32_t soc_sns_aux[5][6];
extern void soc_aux_step(void);
extern int soc_aux_read(unsigned,uint32_t*);
static unsigned delivered[3];
void soc_motion_ready(unsigned i){CHECK(i<3);delivered[i]++;}
static int hasRate(float hz){
    uint32_t word=f32_bits(hz);
    for(unsigned i=44;i+4<=gLastTxLen;i++)if(!memcmp(gLastTx+i,&word,4))return 1;
    return 0;
}
static int testCall; int soc_voice_lease(void){return testCall;} void soc_aux_wake(void){} static int signals; void soc_lift_signal(void){signals++;}
static void motion_test(void){
    uint8_t pb[200];
    gBootAls=2; gTxCount=0; gBlUpdates=0;
    qcom_qrtr_init(&gQrtr,1,mock_qrtr_send,NULL);
    sheng_als_attach();
    CHECK(sizeof gQrtr==0xa98 && gQrtr.client_mask==1);
    feed_ctrl(QCOM_QRTR_NEW_SERVER,400,1,5,16);
    CHECK(gTxCount==6);
    const QshSuid accel={7u,8u},als={9u,10u};
    size_t n=build_suid_event_pb(pb,sizeof pb,"accel",accel);
    feed_ind_pb(5,17,pb,n);
    CHECK(gTxCount==6);
    feed_ind_pb(5,16,pb,n);
    CHECK(gTxCount==7 && decode_last_tx_msgid()==QSH_MSGID_STD_SENSOR_CFG && hasRate(100));
    feed_ind_pb(5,16,pb,n);
    CHECK(gTxCount==7);
    n=build_suid_event_pb(pb,sizeof pb,"ambient_light",als);
    feed_ind_pb(5,16,pb,n);
    feed_ind_pb(5,16,pb,n);
    CHECK(gTxCount==8);
    n=vector_event(pb,sizeof pb,accel,f32_bits(1.0f),0);
    for (unsigned i=0;i<101;++i) feed_ind_pb(5,16,pb,n);
    CHECK(gTxCount==8);
    CHECK(soc_sns_aux[0][1]==101 && (unsigned)soc_sns_aux[0][3]==f32_bits(-2.0f));
    uint32_t frame[7];
    CHECK(soc_aux_read(0,frame)==1 && frame[0]==101 && frame[4]==f32_bits(-2.0f));
    n=vector_event(pb,sizeof pb,accel,0x7fc00000u,0);
    feed_ind_pb(5,16,pb,n);
    CHECK(soc_sns_aux[0][1]==101 && delivered[0]==101);
    const QshSuid back={11,12}, prox={13,14};
    n=build_suid_event_pb(pb,sizeof pb,"ambient_light_back",back);
    feed_ind_pb(5,16,pb,n);
    n=build_suid_event_pb(pb,sizeof pb,"proximity",prox);
    feed_ind_pb(5,16,pb,n);
    CHECK(gTxCount==10 && decode_last_tx_msgid()==QSH_MSGID_STD_ON_CHANGE_CFG);
    n=build_als_event_pb(pb,sizeof pb,back,f32_bits(12.0f),1);
    feed_ind_pb(5,16,pb,n);
    CHECK(soc_aux_read(4,frame)==1 && frame[2]==3 && frame[3]==12000);
    n=prox_event(pb,sizeof pb,prox,1,0);
    feed_ind_pb(5,16,pb,n);
    CHECK(soc_aux_read(3,frame)==1 && frame[2]==2 && frame[3]==1);
    CHECK(gBlUpdates==0);
    sheng_als_notify_display(0); soc_aux_step(); soc_aux_step();
    CHECK(seen10==1 && seen100==1);
    CHECK(gTxCount==13 && decode_last_tx_msgid()==QSH_MSGID_CLIENT_DISABLE_REQ);
    feed_ind_pb(5,16,pb,n);
    CHECK(soc_aux_read(0,frame) && soc_aux_read(3,frame) && soc_sns_aux[3][1]==2);
    extern uint32_t soc_lift_stamp(void);
    for(unsigned blocked=0;blocked<3;blocked++){
        testCall=blocked==0;
        n=wire_event(pb,sizeof pb,prox,blocked==1,0); feed_ind_pb(5,16,pb,n);
        for(unsigned k=0;k<16;k++){
            gNowMs+=100;
            n=k<10?vector_event(pb,sizeof pb,accel,0,0):raised_event(pb,sizeof pb,accel,0,0);
            feed_ind_pb(5,16,pb,n);
        }
        CHECK((soc_lift_stamp()!=0)==(blocked==2));
    }
    sheng_als_notify_display(1);soc_aux_step();soc_aux_step();
    CHECK(seen100==2 && delivered[0]==101);
    CHECK(gTxCount==17 && signals==1 && soc_aux_read(0,frame));
    n=vector_event(pb,sizeof pb,accel,f32_bits(1.0f),0);
    feed_ind_pb(5,16,pb,n);
    CHECK(soc_aux_read(0,frame)==1 && frame[0]==150 && !soc_lift_stamp());
    gNowMs+=2100;
    CHECK(!soc_aux_read(0,frame));
    n=build_als_event_pb(pb,sizeof pb,als,f32_bits(100.0f),1);
    feed_ind_pb(5,16,pb,n);
    CHECK(gBlUpdates==1 && native_als_stats[8]==100000);
    n=build_als_event_pb(pb,sizeof pb,als,f32_bits(0.1f),1);
    feed_ind_pb(5,16,pb,n);
    CHECK(gBlUpdates==2 && native_als_stats[8]==100);
    sheng_als_notify_manual(200<<16);
    n=build_als_event_pb(pb,sizeof pb,als,f32_bits(4000.0f),1);
    feed_ind_pb(5,16,pb,n);
    CHECK(gBlUpdates==2);
    feed_ctrl(QCOM_QRTR_DEL_SERVER,400,1,5,16);
    feed_ind_pb(5,16,pb,n);
    CHECK(gBlUpdates==2 && native_als_stats[1]==1 && !soc_sns_aux[0][0]);
    feed_ctrl(QCOM_QRTR_NEW_SERVER,400,1,5,18);
    CHECK(gTxCount==23);
    n=build_suid_event_pb(pb,sizeof pb,"ambient_light_back",als);
    feed_ind_pb(5,18,pb,n);
    n=build_suid_event_pb(pb,sizeof pb,"ambient_light",als);
    feed_ind_pb(5,18,pb,n);
    CHECK(gTxCount==24 && soc_sns_aux[4][0]==-3);
    gNowMs+=3100;
    soc_aux_step();soc_aux_step();
    CHECK(gTxCount==28);
    sheng_als_notify_display(0);soc_aux_step();
    CHECK(gTxCount==29);
    sheng_als_notify_display(1);soc_aux_step();
    n=build_suid_event_pb(pb,sizeof pb,"proximity",prox);
    feed_ind_pb(5,18,pb,n);
    n=wire_event(pb,sizeof pb,als,1,0);
    feed_ind_pb(5,18,pb,n);
    CHECK(!soc_aux_read(3,frame));
    for(unsigned bad=0;bad<4;bad++){
        n=invalid_prox(pb,sizeof pb,prox,bad,0);
        feed_ind_pb(5,18,pb,n);
        CHECK(!soc_aux_read(3,frame));
    }
    for(unsigned k=0;k<2;k++){
        n=wire_event(pb,sizeof pb,prox,k,0);
        feed_ind_pb(5,18,pb,n);
        CHECK(soc_aux_read(3,frame)==1 && frame[2]==4 && frame[3]==k && frame[4]==3);
    }
    testCall=1; sheng_als_notify_display(0); soc_aux_step();
    CHECK(!soc_aux_read(0,frame) && soc_aux_read(3,frame)==1 && frame[3]==1);
    n=wire_event(pb,sizeof pb,prox,0,0); feed_ind_pb(5,18,pb,n);
    CHECK(soc_aux_read(3,frame)==1 && frame[3]==0);
    testCall=0; soc_aux_step(); CHECK(soc_aux_read(3,frame)==1);
    extern uint32_t soc_pickup[12];
    extern void soc_lift_enable(unsigned);
    const QshSuid pickup={61,62};
    CHECK(soc_pickup[1]==1 && !soc_pickup[2]);
    n=build_suid_event_pb(pb,sizeof pb,"pickup",prox);
    feed_ind_pb(5,18,pb,n);CHECK(!soc_pickup[2]);
    n=build_suid_event_pb(pb,sizeof pb,"pickup",pickup);
    feed_ind_pb(5,18,pb,n);
    CHECK(soc_pickup[2] && soc_pickup[11] && decode_last_tx_msgid()==QSH_MSGID_STD_ON_CHANGE_CFG);
    extern uint32_t soc_pick_trace[2][12];
    uint16_t startTxn=qsh_rd16(gLastTx+33);
    CHECK(soc_pick_trace[1][0]==1 && !soc_pick_trace[1][1]);
    pickup_ack(startTxn+20,0,0);CHECK(!soc_pick_trace[1][1]);
    pickup_ack(startTxn,0,0);pickup_ack(startTxn,0,0);
    CHECK(soc_pick_trace[1][1]==1 && !soc_pick_trace[1][3]);
    n=wire_event(pb,sizeof pb,pickup,1,0);
    feed_ind_pb(5,18,pb,n);
    CHECK(soc_pickup[5]==1 && soc_pickup[6]==1031 && signals==1 && !soc_lift_stamp());
    soc_lift_enable(0);soc_aux_step();
    CHECK(!soc_pickup[0] && !soc_pickup[11] && decode_last_tx_msgid()==QSH_MSGID_CLIENT_DISABLE_REQ);
    pickup_ack(qsh_rd16(gLastTx+33),1,42);
    CHECK(soc_pick_trace[1][2]==1 && soc_pick_trace[1][3]==1 && soc_pick_trace[1][4]==65578);
    feed_ind_pb(5,18,pb,n);CHECK(soc_pickup[5]==1);
    CHECK(soc_pick_trace[1][5]==1 && soc_pick_trace[1][6]==1 && soc_pick_trace[1][9]==1031);
    CHECK(signals==1 && !soc_lift_stamp());
    n=build_suid_event_pb(pb,sizeof pb,"accel",accel);
    feed_ind_pb(5,18,pb,n);CHECK(soc_sns_aux[0][0]==2);
    soc_lift_enable(1);soc_aux_step();
    CHECK(soc_pickup[11] && soc_sns_aux[0][0]==3);
    CHECK(soc_pick_trace[1][0]==2 && soc_pick_trace[0][0]==0);
    pickup_ack((uint16_t)(qsh_rd16(gLastTx+33)-1),0,0);
    CHECK(soc_pick_trace[1][1]==2 && soc_pick_trace[1][3]==1);
    extern uint32_t soc_pick_log[32][12],soc_pick_seq;
    CHECK(soc_pick_seq==3 && soc_pick_log[0][3]==0 && soc_pick_log[1][3]==1031);
    CHECK((soc_pick_log[1][5]&1) && !(soc_pick_log[2][5]&1));
    soc_aux_step();
    CHECK(soc_sns_aux[0][0]==5);
    for(unsigned k=0;k<35;k++){
        uint8_t payload[16]={10,12,0,0,128,63,0,0,0,64,0,0,64,64,16,(uint8_t)k};
        qshpb_writer w;size_t m1=0,m2=0;
        qshpb_writer_init(&w,pb,sizeof pb);
        qshpb_submsg_begin(&w,1,&m1);
        qshpb_put_fixed64(&w,1,pickup.low);qshpb_put_fixed64(&w,2,pickup.high);
        qshpb_submsg_end(&w,m1);qshpb_submsg_begin(&w,2,&m2);
        qshpb_put_fixed32(&w,1,1024);qshpb_put_bytes(&w,3,payload,16);
        qshpb_submsg_end(&w,m2);CHECK(w.err==QSHPB_OK);
        feed_ind_pb(5,18,pb,w.pos);
        uint32_t *r=soc_pick_log[(soc_pick_seq-1)&31];
        CHECK(r[0]==k+4 && r[3]==1024 && r[4]==16 && memcmp(&r[6],payload,16)==0);
    }
    CHECK(signals==1 && !soc_lift_stamp());
    CHECK(soc_sns_aux[0][0]==5);
    uint8_t sample[200];size_t len=0;
    for(unsigned j=0;j<4;j++){
        uint8_t payload[16]={10,12,0,0,128,63,0,0,0,0,0,0,0,0,16,3};
        qshpb_writer w;size_t m1=0,m2=0;
        qshpb_writer_init(&w,pb,sizeof pb);
        qshpb_submsg_begin(&w,1,&m1);
        qshpb_put_fixed64(&w,1,pickup.low);qshpb_put_fixed64(&w,2,pickup.high);
        qshpb_submsg_end(&w,m1);qshpb_submsg_begin(&w,2,&m2);
        qshpb_put_fixed32(&w,1,1024);qshpb_put_bytes(&w,3,payload,16);
        qshpb_submsg_end(&w,m2);CHECK(w.err==QSHPB_OK);
        len=wire_event(sample,sizeof sample,prox,j==0,0);
        feed_ind_pb(5,18,sample,len);
        testCall=j==1;
        feed_ind_pb(5,18,pb,w.pos);
        if(j<2){CHECK(soc_sns_aux[0][0]==5 && signals==1);continue;}
        CHECK(soc_sns_aux[0][0]==3 && signals==1);
        for(unsigned i=0;i<10;i++){
            gNowMs+=20;
            len=j==2?vector_event(sample,sizeof sample,accel,0,0):raised_event(sample,sizeof sample,accel,0,0);
            feed_ind_pb(5,18,sample,len);
        }
        CHECK(signals==(j==2?1:2));
        gNowMs+=1250;soc_aux_step();
        CHECK(soc_sns_aux[0][0]==5);
    }
    soc_lift_enable(0);soc_aux_step();CHECK(soc_sns_aux[0][0]==5);
    sheng_als_notify_display(1);soc_aux_step();
    CHECK(!soc_pickup[11] && soc_sns_aux[0][0]==3);
    soc_lift_enable(1);soc_aux_step();CHECK(!soc_pickup[11]);
    feed_ctrl(QCOM_QRTR_DEL_SERVER,400,1,5,18);CHECK(!soc_pickup[2]);
    feed_ctrl(QCOM_QRTR_NEW_SERVER,400,1,5,19);
    const QshSuid gyro={21,22};
    n=build_suid_event_pb(pb,sizeof pb,"gyro",gyro);
    feed_ind_pb(5,19,pb,n);
    CHECK(decode_last_tx_msgid()==QSH_MSGID_STD_SENSOR_CFG && hasRate(200));
    n=vector_event(pb,sizeof pb,gyro,f32_bits(0.5f),0);
    feed_ind_pb(5,19,pb,n);CHECK(delivered[1]==1);
    sheng_als_notify_display(0);soc_aux_step();
    feed_ind_pb(5,19,pb,n);CHECK(delivered[1]==1 && soc_sns_aux[1][0]==5);
    sheng_als_notify_display(1);soc_aux_step();
    feed_ind_pb(5,19,pb,n);CHECK(delivered[1]==2);
    const QshSuid mag={31,32};
    n=build_suid_event_pb(pb,sizeof pb,"mag",mag);
    feed_ind_pb(5,19,pb,n);
    CHECK(decode_last_tx_msgid()==QSH_MSGID_STD_SENSOR_CFG && hasRate(50));
    n=vector_event(pb,sizeof pb,mag,f32_bits(38.0f),0);
    feed_ind_pb(5,19,pb,n);
    CHECK(soc_aux_read(2,frame)==1 && frame[3]==f32_bits(38.0f) && delivered[1]==2 && delivered[2]==1);
}

int main(void)
{
    test_pb_edge_cases();
    test_f32_to_millilux();
    test_controller_behavior();
    test_lifecycle();
    motion_test();
    printf("PASS qsh_als: %u checks\n", gChecks);
    return 0;
}
