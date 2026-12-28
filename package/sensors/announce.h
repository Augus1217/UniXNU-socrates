#pragma once
// ADSP only. The modem uses the same QRTR core, with a different transport.
// Duplicate only unicast locator and TFTP NEW_SERVER, never client data.
static int socAnnouncement(const uint8_t *p, uint32_t n, uint32_t out[13])
{
    if (!p || n != 52u) return 0;
    __builtin_memcpy(out,p,52);
    if (out[0]!=1u || out[1]!=QCOM_QRTR_NEW_SERVER ||
        out[2]!=1u || out[3]!=QCOM_QRTR_PORT_CTRL || out[4]!=0 ||
        out[5]!=20u || out[6]==QCOM_QRTR_NODE_BROADCAST ||
        out[7]!=QCOM_QRTR_PORT_CTRL || out[8]!=QCOM_QRTR_NEW_SERVER ||
        (out[9]!=QCOM_SERVLOC_SERVICE && out[9]!=4096u) ||
        out[11]!=out[2] || !out[12] || out[12]==0x4001u) return 0;
    out[6]=QCOM_QRTR_NODE_BROADCAST;
    return 1;
}
