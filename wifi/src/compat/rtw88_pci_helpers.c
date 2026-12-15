// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
// Exported PCI TX ring inspection and interrupt-enable helpers required by rtw88_compat.c
// when compiling against upstream lwfinger/rtw88 without out-of-tree patches to pci.c.

#include <linux/pci.h>
#include <rtw88/main.h>
#include <rtw88/pci.h>
#include <rtw88/reg.h>
#include <rtw88/regd.h>

extern const struct rtw_chip_info rtw8822b_hw_spec;
extern const struct rtw_chip_info rtw8822c_hw_spec;
extern const struct rtw_chip_info rtw8821c_hw_spec;
extern const struct rtw_chip_info rtw8814a_hw_spec;

static const struct rtw_pci_info rtw88_pci_info_8822be = {
    .chip_info = &rtw8822b_hw_spec,
    .pci_gen   = &rtw_pci_gen_new,
};
static const struct rtw_pci_info rtw88_pci_info_8822ce = {
    .chip_info = &rtw8822c_hw_spec,
    .pci_gen   = &rtw_pci_gen_new,
};
static const struct rtw_pci_info rtw88_pci_info_8821ce = {
    .chip_info = &rtw8821c_hw_spec,
    .pci_gen   = &rtw_pci_gen_new,
};
static const struct rtw_pci_info rtw88_pci_info_8814ae = {
    .chip_info = &rtw8814a_hw_spec,
    .pci_gen   = &rtw_pci_gen_new,
};

const struct rtw_pci_info *rtw88_pci_info_for_device(u16 device)
{
    switch (device) {
    case 0xB822:
        return &rtw88_pci_info_8822be;
    case 0xC822:
    case 0xC82F:
        return &rtw88_pci_info_8822ce;
    case 0xC821:
    case 0xB821:
        return &rtw88_pci_info_8821ce;
    case 0x8813:
        return &rtw88_pci_info_8814ae;
    default:
        return NULL;
    }
}

void rtw88_force_us_regd_state(struct rtw_dev *rtwdev)
{
    if (!rtwdev)
        return;
    /* Allow user/driver US regulatory override even if EFuse had a locked country code */
    rtwdev->regd.state = RTW_REGD_STATE_WORLDWIDE;
}

u32 rtw88_be_ring_avail(struct rtw_dev *rtwdev)
{
    const struct rtw_pci *rtwpci;
    const struct rtw_pci_ring *r;
    int avail;

    if (!rtwdev || !rtwdev->priv)
        return 0;

    rtwpci = (const struct rtw_pci *)rtwdev->priv;
    r = &rtwpci->tx_rings[RTW_TX_QUEUE_BE].r;
    if (!r->len)
        return 0;

    avail = avail_desc(r->wp, r->rp, r->len);
    return avail > 0 ? (u32)avail : 0;
}

void rtw88_get_be_ring_state(struct rtw_dev *rtwdev,
                             u32 *sw_wp, u32 *sw_rp, u32 *qlen)
{
    const struct rtw_pci *rtwpci;
    const struct rtw_pci_tx_ring *ring;

    if (!rtwdev || !rtwdev->priv) {
        if (sw_wp) *sw_wp = 0;
        if (sw_rp) *sw_rp = 0;
        if (qlen) *qlen = 0;
        return;
    }

    rtwpci = (const struct rtw_pci *)rtwdev->priv;
    ring = &rtwpci->tx_rings[RTW_TX_QUEUE_BE];
    if (sw_wp) *sw_wp = ring->r.wp;
    if (sw_rp) *sw_rp = ring->r.rp;
    if (qlen) *qlen = ring->queue.qlen;
}

void rtw88_get_be_bd(struct rtw_dev *rtwdev, u32 idx,
                     u32 *dma0, u32 *dma1,
                     u16 *bufsz0, u16 *bufsz1, u16 *psb0)
{
    const struct rtw_pci *rtwpci;
    const struct rtw_pci_ring *r;
    const struct rtw_pci_tx_buffer_desc *bd;
    u32 desc_sz;

    if (dma0) *dma0 = 0;
    if (dma1) *dma1 = 0;
    if (bufsz0) *bufsz0 = 0;
    if (bufsz1) *bufsz1 = 0;
    if (psb0) *psb0 = 0;

    if (!rtwdev || !rtwdev->priv || !rtwdev->chip)
        return;

    rtwpci = (const struct rtw_pci *)rtwdev->priv;
    r = &rtwpci->tx_rings[RTW_TX_QUEUE_BE].r;
    if (!r->head || !r->len || idx >= r->len)
        return;

    desc_sz = r->desc_size ? r->desc_size : rtwdev->chip->tx_buf_desc_sz;
    if (desc_sz < 2 * sizeof(struct rtw_pci_tx_buffer_desc))
        return;

    bd = (const struct rtw_pci_tx_buffer_desc *)(r->head + idx * desc_sz);
    if (dma0) *dma0 = le32_to_cpu(bd[0].dma);
    if (bufsz0) *bufsz0 = le16_to_cpu(bd[0].buf_size);
    if (psb0) *psb0 = le16_to_cpu(bd[0].psb_len);
    if (dma1) *dma1 = le32_to_cpu(bd[1].dma);
    if (bufsz1) *bufsz1 = le16_to_cpu(bd[1].buf_size);
}

void rtw_pci_enable_interrupt(struct rtw_dev *rtwdev,
                              struct rtw_pci *rtwpci, bool exclude_rx)
{
    const struct rtw_pci_gen *pci_gen;
    u32 imr0_unmask;
    u32 imr1_unmask;
    unsigned long flags;

    if (!rtwdev || !rtwpci || !rtwpci->gen)
        return;

    pci_gen = rtwpci->gen;
    imr0_unmask = exclude_rx ? (IMR_ROK | IMR_RDU) : 0;
    imr1_unmask = exclude_rx ? IMR_RXFOVW : 0;

    spin_lock_irqsave(&rtwpci->hwirq_lock, flags);
    rtw_write32(rtwdev, RTK_PCI_HIMR0, pci_gen->irq_mask[0] & ~imr0_unmask);
    rtw_write32(rtwdev, RTK_PCI_HIMR1, pci_gen->irq_mask[1] & ~imr1_unmask);
    if (rtw_chip_wcpu_3081(rtwdev))
        rtw_write32(rtwdev, RTK_PCI_HIMR3, pci_gen->irq_mask[3]);
    rtwpci->irq_enabled = true;
    spin_unlock_irqrestore(&rtwpci->hwirq_lock, flags);
}
