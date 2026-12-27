// SPDX-License-Identifier: BSD-2-Clause-Patent
// Pure-C++ SM8550 (socrates) AudioReach VCPM duplex voice call graph builder.
// Uses out-of-band (OOB) APM_CMD_GRAPH_OPEN in mapped DMA memory + in-band
// SET_CFG / PREPARE / START / STOP / CLOSE over GLINK "adsp_apps" GPR.
// Connects MPSS MVM/CVS (via VCPM 0x4 + VSID 0x11c05000/0x11dc5000) to
// Secondary MI2S (48 kHz S16 stereo) and CODEC_DMA_TX3 (48 kHz S16 stereo).
#pragma once
#include <stdint.h>
#include <string.h>
#include "ShengGpr.h"
#include "ShengAudioReach.h"
#include "SocratesPlayback.h"

namespace socvoice {

constexpr uint32_t kVcpmIid = 4u;
constexpr uint32_t kOobOffset = 49152u; // 48 KiB into 64 KiB DMA buffer (16 KiB aligned, 16 KiB free)
constexpr uint32_t kOobSize = 16384u;

// Subgraph IDs (non-overlapping with socplay 0x4001/0x4002 and socmic 0x4011/0x4012)
constexpr uint32_t kSgRxStrm = 0xB0000040u;
constexpr uint32_t kSgRxDev  = 0x00004022u;
constexpr uint32_t kSgTxDev  = 0x00004021u;
constexpr uint32_t kSgTxStrm = 0xB000003Fu;

// Container IDs
constexpr uint32_t kContRxStrm = 0xE000004Eu;
constexpr uint32_t kContRxDev  = 0x00005022u;
constexpr uint32_t kContTxDev  = 0x00005021u;
constexpr uint32_t kContTxStrm = 0xE000004Du;

// Voice RX stream module IIDs (matching VCPM module map)
constexpr uint32_t kIidMboxRx   = 0x41B1u; // 0x07001057 Voice RX Mailbox
constexpr uint32_t kIidVocDec   = 0x41B3u; // 0x07001009 VOC_DEC
constexpr uint32_t kIidRxTrm    = 0x41DEu; // 0x07001087 MODULE_ID_TRM (Timed Renderer)
constexpr uint32_t kIidRxDtmf   = 0x421Fu; // 0x07001018 Voice RX DTMF/Resampler
constexpr uint32_t kIidRxTiming = 0x43FCu; // 0x07001074 Voice RX Timing
constexpr uint32_t kIidRxPost   = 0x41B5u; // 0x07001088 Voice RX Post
constexpr uint32_t kIidRxSync   = 0x41B6u; // 0x07001096 Voice RX Sync
constexpr uint32_t kModMfc      = 0x07001015u; // Media Format Converter (resampler + ch map)
constexpr uint32_t kIidRxCnv    = 0x6093u; // 0x07001015 MFC -> 48k stereo
constexpr uint32_t kIidRxI2s    = 0x6090u; // 0x0700100A Secondary MI2S Sink

// Voice TX stream module IIDs
constexpr uint32_t kIidTxDma    = 0x6091u; // 0x07001024 CODEC_DMA_SOURCE TX3
constexpr uint32_t kIidTxCnv    = 0x6092u; // 0x07001015 MFC -> 16k mono
constexpr uint32_t kIidTxPre    = 0x41AAu; // 0x0700101B Voice TX Pre
constexpr uint32_t kIidTxSync   = 0x41ABu; // 0x07001095 Voice TX Sync
constexpr uint32_t kIidTxPost   = 0x41ACu; // 0x07001089 Voice TX Post
constexpr uint32_t kIidVocEnc   = 0x41AEu; // 0x07001008 VOC_ENC
constexpr uint32_t kIidMboxTx   = 0x41B0u; // 0x07001056 Voice TX Mailbox

struct Writer {
    uint8_t *buf;
    uint32_t pos;
    uint32_t cap;
    bool overflow;

    void put32(uint32_t v) {
        if (pos + 4u > cap) { overflow = true; return; }
        buf[pos + 0] = uint8_t(v);
        buf[pos + 1] = uint8_t(v >> 8);
        buf[pos + 2] = uint8_t(v >> 16);
        buf[pos + 3] = uint8_t(v >> 24);
        pos += 4u;
    }
    void set32(uint32_t at, uint32_t v) {
        if (at + 4u <= pos) {
            buf[at + 0] = uint8_t(v);
            buf[at + 1] = uint8_t(v >> 8);
            buf[at + 2] = uint8_t(v >> 16);
            buf[at + 3] = uint8_t(v >> 24);
        }
    }
    uint32_t beginParam(uint32_t iid, uint32_t pid) {
        const uint32_t at = pos;
        put32(iid); put32(pid); put32(0u); put32(0u);
        return at;
    }
    void endParam(uint32_t at) {
        while (!overflow && ((pos - at) & 7u)) put32(0u);
        set32(at + 8u, pos - at - 16u);
    }
};

// Build the complete 4-subgraph duplex Voice Call GRAPH_OPEN payload into OOB memory.
// Returns 8-byte aligned payload size in bytes, or 0 on overflow.
inline uint32_t buildOpenPayload(uint8_t *out, uint32_t cap, uint32_t /*vsid*/) {
    Writer w = {out, 0u, cap, false};

    // 1. APM_PARAM_ID_SUB_GRAPH_CONFIG (0x08001001) - 4 subgraphs
    {
        const uint32_t at = w.beginParam(AR_APM_IID, 0x08001001u);
        w.put32(4u);
        // RX Stream (voice scenario=3, dir=2 RX, perf=1, VSID=DONT_CARE per stock Tutu ACDB, bound via VCPM_PARAM_ID_VSID)
        w.put32(kSgRxStrm); w.put32(4u);
        w.put32(0x0800100Eu); w.put32(4u); w.put32(1u);
        w.put32(0x0800100Fu); w.put32(4u); w.put32(2u);
        w.put32(0x08001010u); w.put32(4u); w.put32(3u);
        w.put32(0x080010CCu); w.put32(4u); w.put32(0xFFFFFFFFu);
        // RX Device (Secondary MI2S + MFC, dir=2 RX, perf=2 LL, scenario=0xFFFFFFFF device-shared)
        w.put32(kSgRxDev); w.put32(3u);
        w.put32(0x0800100Eu); w.put32(4u); w.put32(2u);
        w.put32(0x0800100Fu); w.put32(4u); w.put32(2u);
        w.put32(0x08001010u); w.put32(4u); w.put32(0xFFFFFFFFu);
        // TX Device (CODEC_DMA TX3 + MFC, dir=1 TX, perf=2 LL, scenario=0xFFFFFFFF device-shared)
        w.put32(kSgTxDev); w.put32(3u);
        w.put32(0x0800100Eu); w.put32(4u); w.put32(2u);
        w.put32(0x0800100Fu); w.put32(4u); w.put32(1u);
        w.put32(0x08001010u); w.put32(4u); w.put32(0xFFFFFFFFu);
        // TX Stream (voice scenario=3, dir=1 TX, perf=1, VSID=DONT_CARE per stock Tutu ACDB, bound via VCPM_PARAM_ID_VSID)
        w.put32(kSgTxStrm); w.put32(4u);
        w.put32(0x0800100Eu); w.put32(4u); w.put32(1u);
        w.put32(0x0800100Fu); w.put32(4u); w.put32(1u);
        w.put32(0x08001010u); w.put32(4u); w.put32(3u);
        w.put32(0x080010CCu); w.put32(4u); w.put32(0xFFFFFFFFu);
        w.endParam(at);
    }

    // 2. APM_PARAM_ID_CONTAINER_CONFIG (0x08001000) - 4 containers
    {
        const uint32_t at = w.beginParam(AR_APM_IID, 0x08001000u);
        w.put32(4u);
        // Voice RX Stream container (with VCPM voice flags 0x08001174=1, 0x0800124d=1)
        w.put32(kContRxStrm); w.put32(7u);
        w.put32(0x08001014u); w.put32(4u); w.put32(GPR_DOMAIN_ADSP);
        w.put32(0x08001013u); w.put32(4u); w.put32(0x3E80u);
        w.put32(0x08001011u); w.put32(8u); w.put32(1u); w.put32(0x0B001001u);
        w.put32(0x08001012u); w.put32(4u); w.put32(1u);
        w.put32(0x080010CBu); w.put32(4u); w.put32(0xFFFFFFFFu);
        w.put32(0x08001174u); w.put32(4u); w.put32(1u);
        w.put32(0x0800124Du); w.put32(4u); w.put32(1u);
        // RX Device container
        w.put32(kContRxDev); w.put32(4u);
        w.put32(0x08001011u); w.put32(8u); w.put32(1u); w.put32(0x0B001001u);
        w.put32(0x08001012u); w.put32(4u); w.put32(4u);
        w.put32(0x08001013u); w.put32(4u); w.put32(8192u);
        w.put32(0x08001014u); w.put32(4u); w.put32(GPR_DOMAIN_ADSP);
        // TX Device container
        w.put32(kContTxDev); w.put32(4u);
        w.put32(0x08001011u); w.put32(8u); w.put32(1u); w.put32(0x0B001001u);
        w.put32(0x08001012u); w.put32(4u); w.put32(4u);
        w.put32(0x08001013u); w.put32(4u); w.put32(8192u);
        w.put32(0x08001014u); w.put32(4u); w.put32(GPR_DOMAIN_ADSP);
        // Voice TX Stream container
        w.put32(kContTxStrm); w.put32(7u);
        w.put32(0x08001014u); w.put32(4u); w.put32(GPR_DOMAIN_ADSP);
        w.put32(0x08001013u); w.put32(4u); w.put32(0x3E80u);
        w.put32(0x08001011u); w.put32(8u); w.put32(1u); w.put32(0x0B001001u);
        w.put32(0x08001012u); w.put32(4u); w.put32(1u);
        w.put32(0x080010CBu); w.put32(4u); w.put32(0xFFFFFFFFu);
        w.put32(0x08001174u); w.put32(4u); w.put32(1u);
        w.put32(0x0800124Du); w.put32(4u); w.put32(1u);
        w.endParam(at);
    }

    // 3. APM_PARAM_ID_MODULES_LIST (0x08001002) - 4 lists (9 core modules: MAILBOX_RX->VOC_DEC->TRM->MFC->I2S + DMA->MFC->VOC_ENC->MAILBOX_TX)
    {
        const uint32_t at = w.beginParam(AR_APM_IID, 0x08001002u);
        w.put32(4u);
        // RX Stream: MAILBOX_RX -> VOC_DEC -> TRM
        w.put32(kSgRxStrm); w.put32(kContRxStrm); w.put32(3u);
        w.put32(0x07001057u); w.put32(kIidMboxRx);
        w.put32(0x07001009u); w.put32(kIidVocDec);
        w.put32(0x07001087u); w.put32(kIidRxTrm);
        // RX Device: MFC -> I2S_SINK
        w.put32(kSgRxDev); w.put32(kContRxDev); w.put32(2u);
        w.put32(kModMfc); w.put32(kIidRxCnv);
        w.put32(AR_MOD_I2S_SINK); w.put32(kIidRxI2s);
        // TX Device: CODEC_DMA_SOURCE -> MFC
        w.put32(kSgTxDev); w.put32(kContTxDev); w.put32(2u);
        w.put32(AR_MOD_CODEC_DMA_SOURCE); w.put32(kIidTxDma);
        w.put32(kModMfc); w.put32(kIidTxCnv);
        // TX Stream: VOC_ENC -> MAILBOX_TX
        w.put32(kSgTxStrm); w.put32(kContTxStrm); w.put32(2u);
        w.put32(0x07001008u); w.put32(kIidVocEnc);
        w.put32(0x07001056u); w.put32(kIidMboxTx);
        w.endParam(at);
    }

    // 4. APM_PARAM_ID_MODULE_PROP (0x08001003) - port counts for all 9 modules
    {
        const uint32_t at = w.beginParam(AR_APM_IID, 0x08001003u);
        const struct { uint32_t iid, in_p, out_p; } mods[] = {
            {kIidMboxRx, 0, 1}, {kIidVocDec, 1, 1}, {kIidRxTrm, 1, 1},
            {kIidRxCnv,  1, 1}, {kIidRxI2s,  1, 0},
            {kIidTxDma,  0, 1}, {kIidTxCnv,  1, 1},
            {kIidVocEnc, 1, 1}, {kIidMboxTx, 1, 0},
        };
        w.put32(uint32_t(sizeof(mods) / sizeof(*mods)));
        for (const auto &m : mods) {
            w.put32(m.iid); w.put32(1u);
            w.put32(0x08001015u); w.put32(8u); w.put32(m.in_p); w.put32(m.out_p);
        }
        w.endParam(at);
    }

    // 5. APM_PARAM_ID_MODULE_CONN (0x08001004) - 7 direct data links (4 RX + 3 TX)
    {
        const uint32_t at = w.beginParam(AR_APM_IID, 0x08001004u);
        const struct { uint32_t s, sp, d, dp; } links[] = {
            // RX chain: Mailbox -> VOC_DEC -> TRM -> MFC -> I2S_SINK
            {kIidMboxRx, 3, kIidVocDec, 2},
            {kIidVocDec, 1, kIidRxTrm,  2},
            {kIidRxTrm,  1, kIidRxCnv,  2},
            {kIidRxCnv,  1, kIidRxI2s,  2},
            // TX chain: CODEC_DMA -> MFC -> VOC_ENC -> Mailbox
            {kIidTxDma,  1, kIidTxCnv,  2},
            {kIidTxCnv,  1, kIidVocEnc, 2},
            {kIidVocEnc, 1, kIidMboxTx, 4},
        };
        w.put32(uint32_t(sizeof(links) / sizeof(*links)));
        for (const auto &l : links) {
            w.put32(l.s); w.put32(l.sp); w.put32(l.d); w.put32(l.dp);
        }
        w.endParam(at);
    }

    // 6. VCPM Module Map (iid=4, pid=0x08001162) for RX & TX voice stream subgraphs
    {
        const uint32_t at = w.beginParam(kVcpmIid, 0x08001162u);
        w.put32(2u); // 2 subgraphs
        // RX Stream: DECODER + RX_MAILBOX + RX_TRM
        w.put32(kSgRxStrm); w.put32(1u);
        w.put32(0x080011B2u); w.put32(28u); w.put32(3u);
        w.put32(0x0800117Bu); w.put32(kIidVocDec);
        w.put32(0x0800117Cu); w.put32(kIidMboxRx);
        w.put32(0x080011ACu); w.put32(kIidRxTrm);
        // TX Stream: ENCODER + TX_MAILBOX
        w.put32(kSgTxStrm); w.put32(1u);
        w.put32(0x080011B2u); w.put32(20u); w.put32(2u);
        w.put32(0x08001177u); w.put32(kIidVocEnc);
        w.put32(0x08001178u); w.put32(kIidMboxTx);
        w.endParam(at);
    }

    if (w.overflow || (w.pos & 7u)) return 0u;
    return w.pos;
}

inline uint32_t configRx(uint8_t *b, uint32_t n, uint32_t token) {
    // Secondary MI2S sink (48 kHz S16 stereo) + RX MFC output format (48 kHz 16-bit 2ch FL/FR)
    const uint32_t i2s[]    = {0u, 1u, 2u | (1u << 16), 0u};
    const uint32_t format[] = {48000u, 16u | (2u << 16), 1u, 0u};
    const uint32_t factor[] = {1u, 0u};
    const uint32_t mfcOut[] = {48000u, 16u | (2u << 16), 1u | (2u << 16)};
    const ArParam params[] = {
        {kIidRxI2s, 0x08001019u, sizeof i2s,    reinterpret_cast<const uint8_t *>(i2s)},
        {kIidRxI2s, 0x08001017u, sizeof format, reinterpret_cast<const uint8_t *>(format)},
        {kIidRxI2s, 0x08001018u, sizeof factor, reinterpret_cast<const uint8_t *>(factor)},
        {kIidRxCnv, 0x08001024u, sizeof mfcOut, reinterpret_cast<const uint8_t *>(mfcOut)},
    };
    return ar_set_cfg(b, n, socplay::client, token, AR_APM_IID, params, 4u);
}

inline uint32_t configTx(uint8_t *b, uint32_t n, uint32_t token) {
    // CODEC_DMA TX3 (48 kHz S16 stereo) + TX MFC output format (16 kHz 16-bit 1ch mono)
    const uint32_t hwMf[]   = {48000u, 16u | (2u << 16), 1u, 0u};
    const uint32_t factor[] = {1u, 0u};
    const uint32_t dmaCfg[] = {1u, 4u, 3u, 0u};
    const uint32_t pwr[]    = {0u, 0u};
    const uint32_t mfcOut[] = {16000u, 16u | (1u << 16), 1u};
    const ArParam params[] = {
        {kIidTxDma, 0x08001017u, sizeof hwMf,   reinterpret_cast<const uint8_t *>(hwMf)},
        {kIidTxDma, 0x08001018u, sizeof factor, reinterpret_cast<const uint8_t *>(factor)},
        {kIidTxDma, 0x08001063u, sizeof dmaCfg, reinterpret_cast<const uint8_t *>(dmaCfg)},
        {kIidTxDma, 0x08001176u, sizeof pwr,    reinterpret_cast<const uint8_t *>(pwr)},
        {kIidTxCnv, 0x08001024u, sizeof mfcOut, reinterpret_cast<const uint8_t *>(mfcOut)},
    };
    return ar_set_cfg(b, n, socplay::client, token, AR_APM_IID, params, 5u);
}

inline uint32_t configVcpm(uint8_t *b, uint32_t n, uint32_t token, uint32_t vsid) {
    // Official vcpm_api.h: bind VSID (0x080011BC), TX ch (0x08001310), TTY off (0x080011E4),
    // vol steps (0x0800116C), and cal keys (0x0800116B: VOLUME_LEVEL 0=MAX, VOL_BOOST 0, BWE 1).
    const uint32_t vsidBody[]   = {vsid};
    const uint32_t txChBody[]   = {vsid, 1u};
    const uint32_t ttyBody[]    = {vsid, 0u};
    const uint32_t volSteps[]   = {vsid, 5u};
    const uint32_t calBody[]    = {vsid, 3u,
                                   0x08001166u, 0u,  // VCPM_CAL_KEY_ID_VOLUME_LEVEL = 0 (MAX)
                                   0x080011B6u, 0u,  // VCPM_CAL_KEY_ID_VOL_BOOST = 0
                                   0x08001167u, 1u}; // VCPM_CAL_KEY_ID_BWE = 1
    const ArParam params[] = {
        {kVcpmIid, 0x080011BCu, sizeof vsidBody, reinterpret_cast<const uint8_t *>(vsidBody)},
        {kVcpmIid, 0x08001310u, sizeof txChBody, reinterpret_cast<const uint8_t *>(txChBody)},
        {kVcpmIid, 0x080011E4u, sizeof ttyBody,  reinterpret_cast<const uint8_t *>(ttyBody)},
        {kVcpmIid, 0x0800116Cu, sizeof volSteps, reinterpret_cast<const uint8_t *>(volSteps)},
        {kVcpmIid, 0x0800116Bu, sizeof calBody,  reinterpret_cast<const uint8_t *>(calBody)},
    };
    return ar_set_cfg(b, n, socplay::client, token, AR_APM_IID, params, 5u);
}

inline uint32_t getActiveCalKeys(uint8_t *b, uint32_t n, uint32_t token) {
    uint32_t q[19] = {}; // sg_id, max=8, num=0, 8*(k,v)
    q[0] = kSgRxStrm;
    q[1] = 8u;
    const ArParam p = {kVcpmIid, 0x080011C1u, sizeof q, reinterpret_cast<const uint8_t *>(q)};
    return ar_get_cfg(b, n, socplay::client, token, AR_APM_IID, &p, 1u);
}

inline uint32_t control(uint8_t *b, uint32_t n, uint32_t token, uint32_t opcode) {
    const uint32_t sgs[] = {kSgRxDev, kSgRxStrm, kSgTxDev, kSgTxStrm};
    return ar_graph_command_list(b, n, AR_APM_IID, token, opcode, sgs, 4u);
}

} // namespace socvoice
