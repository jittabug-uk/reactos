/*	$OpenBSD: if_bge.c,v 1.409 2026/09/18 17:15:51 bluhm Exp $	*/

/*
 * Copyright (c) 2001 Wind River Systems
 * Copyright (c) 1997, 1998, 1999, 2001
 *	Bill Paul <wpaul@windriver.com>.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by Bill Paul.
 * 4. Neither the name of the author nor the names of any co-contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY Bill Paul AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL Bill Paul OR THE VOICES IN HIS HEAD
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 *
 * $FreeBSD: if_bge.c,v 1.25 2002/11/14 23:54:49 sam Exp $
 */

#include "bcm57785-hw.h"
#include <stddef.h>

/* BCM57785-PG103-R: initialization sequence, RCBs, coalescing, mailboxes.
 * Model-tested only. External platform must establish/reset chip ownership.
 * Keep the register access and engine lifecycle separate. */
#define GRC_MODE 0x6800u
#define HOST_SEND 0x20000u
#define ENDIAN_MASK 0x36u
#define ENDIAN_MODE 0x34u
#define HC_MODE 0x3c00u
#define HC_STATUS 0x3c04u
#define HC_ERROR 4u
#define HC_RESET_ENABLE 3u
#define HC_STATUS_32 0x100u
#define RX_STD_THRESH 0x2c18u
#define RX_STD_LWM 0x2d00u
#define RX_JUMBO_LWM 0x2d04u
#define RX_REPL_THRESH 8u
#define RX_REPL_LWM 4u
#define RX_JUMBO_FLAGS 0x2448u
#define RX_JUMBO_MB 0x274u
#define RX_STD_RCB 0x2450u
#define TX_RCB 0x100u
#define RETURN_RCB 0x200u
#define DISABLED 2u
#define RX_MB 0x26cu
#define TX_MB 0x304u
#define RETURN_MB 0x284u
#define RX_MAX_STEP 8u
#define SEND_RINGS 2u
#define RETURN_RINGS 4u
_Static_assert(sizeof(((struct bcm_dma *)0)->status)>=80,"reserve full legacy status capacity");

/* Queue engine register addresses and reset/enable mask from TG3/BGE.
 * Exclude 5700-only blocks, memory arbiter and buffer manager: the latter
 * are needed for SRAM access on this family. No writes or reset here. */
int bcm_dma_queues_idle(void *ctx,int (*guard)(void *),
    int (*read)(void *,enum bcm_space,unsigned,uint32_t *),
    unsigned *failed_reg,uint32_t *observed){
    static const unsigned modes[]={0x2c00,0x2000,0x2400,0x2800,0x3000,
                                  0x1400,0x1800,0x0c00,0x1000,0x1c00};
    if(!guard||!read||!failed_reg||!observed)return 0;
    for(unsigned i=0;i<sizeof(modes)/sizeof(modes[0]);i++){
        *failed_reg=modes[i];*observed=UINT32_MAX;
        if(!guard(ctx)||!read(ctx,BCM_MMIO,modes[i],observed)||
           *observed==UINT32_MAX||(*observed&3u))return 0;
    }
    *failed_reg=0;*observed=0;
    return guard(ctx);
}
void bcm_hw_quarantine(struct bcm_hw *h){
    if(h){h->state=BCM_HW_FAULT;bcm_rings_detach(&h->rings);}
}
static int fail(struct bcm_hw *h){bcm_hw_quarantine(h);return 0;}
static int read_reg(struct bcm_hw *h,enum bcm_space s,unsigned reg,uint32_t *v){
    return h->io.read(h->io.ctx,s,reg,v)&&*v!=UINT32_MAX;
}
/* Write only documented read/write registers, with a posted-write flush
 * and exact readback. Fail closed on a disappearing or mismatched target. */
static int checked(struct bcm_hw *h,enum bcm_space s,unsigned reg,uint32_t value){
    uint32_t actual;
    return h->io.write(h->io.ctx,s,reg,value)&&read_reg(h,s,reg,&actual)&&actual==value;
}
static int stage_write(struct bcm_hw *h,enum bcm_space s,unsigned reg,uint32_t value){
    return h->io.quiescent(h->io.ctx)&&checked(h,s,reg,value);
}
/* TG3 tg3_setup_rxbd_thresholds and BGE bge_blockinit program the
 * separate replenishment low-watermarks on 57765-class silicon, but
 * do not require those writes to echo. Physical build 61 B0 reads 0
 * from STD_REPLENISH_LWM after writing 4. Retain BGE's requested 4
 * and exact standard replenish threshold 8. Only these two distinct
 * non-address fields may return zero on B0; jumbo is disabled.
 * No zero exception for A0, unreadable registers, or active controls. */
static int replenish_lwm(struct bcm_hw *h,uint32_t chip,unsigned reg,int write){
    uint32_t v;
    if(reg!=RX_STD_LWM&&reg!=RX_JUMBO_LWM)return 0;
    if(!h->io.quiescent(h->io.ctx)||
       (write&&!h->io.write(h->io.ctx,BCM_MMIO,reg,RX_REPL_LWM))||
       !h->io.quiescent(h->io.ctx)||!read_reg(h,BCM_MMIO,reg,&v))return 0;
    return v==RX_REPL_LWM||(chip==0x57785100u&&v==0);
}
static const struct {unsigned reg;uint32_t value;} hc_params[]={
    {0x3c08,150},{0x3c0c,300},{0x3c10,64},{0x3c14,8},
    {0x3c20,0},{0x3c24,0}
};
static int rcb(struct bcm_hw *h,enum bcm_space s,unsigned reg,uint32_t base,uint32_t flags,uint32_t nic){
    return stage_write(h,s,reg+8,DISABLED)&&stage_write(h,s,reg,0)&&
           stage_write(h,s,reg+4,base)&&stage_write(h,s,reg+12,nic)&&
           stage_write(h,s,reg+8,flags);
}
static int notify(void *ctx,enum bcm_mailbox mb,unsigned next){
    struct bcm_hw *h=ctx;
    if(h->state!=BCM_HW_LIVE||!h->io.ready(h->io.ctx))return fail(h);
    unsigned *old,count,reg,step=1;
    if(mb==BCM_RX_PRODUCER){old=&h->rx;count=BCM_RX_COUNT;reg=RX_MB;step=RX_MAX_STEP;}
    else if(mb==BCM_TX_PRODUCER){old=&h->tx;count=BCM_TX_COUNT;reg=TX_MB;}
    else if(mb==BCM_RETURN_CONSUMER){old=&h->ret;count=BCM_RX_COUNT;reg=RETURN_MB;}
    else return fail(h);
    if(next>=count)return fail(h);
    unsigned n=(next-*old)&(count-1u);
    if(mb==BCM_RX_PRODUCER&&!h->rx_published){
        if(*old||n!=BCM_RX_BUFFERS)return fail(h);
    } else if(n!=1)return fail(h);
    /* The receive producer mailbox has a documented small-increment
     * workaround on this family. Publish in bounded strides, including wrap. */
    __atomic_thread_fence(__ATOMIC_RELEASE);
    while(n){
        unsigned k=n>step?step:n;
        unsigned v=(*old+k)&(count-1u);
        if(!h->io.ready(h->io.ctx)||!checked(h,BCM_MMIO,reg,v))return fail(h);
        *old=v;n-=k;
    }
    if(mb==BCM_RX_PRODUCER)h->rx_published=1;
    return 1;
}
static int snapshot(void *ctx,struct bcm_snapshot *out){
    struct bcm_hw *h=ctx;uint32_t words[8];
    if(h->state!=BCM_HW_LIVE||!h->io.ready(h->io.ctx)||
       !h->io.snapshot(h->io.ctx,words)||!bcm_legacy_status(words,out))return fail(h);
    return 1;
}
int bcm_hw_stage(struct bcm_hw *h,const struct bcm_hw_io *io,
                 volatile struct bcm_dma *d,uint64_t phys,uint32_t chip_id){
    if(!h||h->state!=BCM_HW_NEW||!io||!io->read||!io->write||
       !io->quiescent||!io->ready||!io->snapshot)return 0;
    if(chip_id!=0x57785000u&&chip_id!=0x57785100u)return fail(h);
    h->io=*io;h->chip_id=chip_id;
    uint32_t mode,hc,jumbo;
    if(!io->quiescent(io->ctx)||
       !read_reg(h,BCM_MMIO,GRC_MODE,&mode)||
       (mode&(HOST_SEND|ENDIAN_MASK))!=(HOST_SEND|ENDIAN_MODE)||
       !read_reg(h,BCM_MMIO,HC_MODE,&hc)||(hc&HC_RESET_ENABLE)||
       !read_reg(h,BCM_MMIO,RX_JUMBO_FLAGS,&jumbo))return fail(h);
    unsigned bad;uint32_t observed;
    if(!bcm_dma_queues_idle(io->ctx,io->quiescent,io->read,&bad,&observed))return fail(h);
    struct bcm_ring_io ringio={h,snapshot,notify};
    if(!bcm_rings_prepare(&h->rings,d,phys,&ringio))return fail(h);
    uint32_t base=h->rings.phys;
    /* Adapted from OpenBSD bge_blockinit, BCM57765-family (57785 ASIC).
     * Explicitly disable every supported ring before configuring ring 0.
     * No engine-enable bits, PCI command writes or resets in this step. */
    h->phase="DISABLE SEND AND RETURN RCBS";
    for(unsigned i=0;i<SEND_RINGS;i++)
        if(!rcb(h,BCM_SRAM,TX_RCB+16*i,0,DISABLED,0))return fail(h);
    for(unsigned i=0;i<RETURN_RINGS;i++)
        if(!rcb(h,BCM_SRAM,RETURN_RCB+16*i,0,(BCM_RX_COUNT<<16)|DISABLED,0)||
           !stage_write(h,BCM_MMIO,RETURN_MB+8*i,0))return fail(h);
    /* TG3 programs only BDINFO_FLAGS_DISABLED when jumbo RX is off.
     * B0 build 60 returned 2 after writing 3: extended RX descriptors
     * are irrelevant when disabled. Require the exact disabled word,
     * zero host addresses and producer. Do not rewrite the inactive
     * jumbo NIC-local SRAM address (TG3 leaves it untouched). */
    h->phase="JUMBO RING DISABLE";
    if(!stage_write(h,BCM_MMIO,RX_JUMBO_FLAGS,DISABLED)||
       !stage_write(h,BCM_MMIO,0x2440,0)||!stage_write(h,BCM_MMIO,0x2444,0)||
       !stage_write(h,BCM_MMIO,RX_JUMBO_MB,0)||
       !stage_write(h,BCM_MMIO,0x30c,0))return fail(h);
    h->phase="STANDARD RX RCB";
    if(!rcb(h,BCM_MMIO,RX_STD_RCB,base+offsetof(struct bcm_dma,rx),BCM_STD_RCB_FLAGS,0x6000))return fail(h);
    h->phase="SEND AND RETURN RCB";
    if(!rcb(h,BCM_SRAM,TX_RCB,base+offsetof(struct bcm_dma,tx),BCM_TX_COUNT<<16,0x4000)||
       !rcb(h,BCM_SRAM,RETURN_RCB,base+offsetof(struct bcm_dma,ret),BCM_RX_COUNT<<16,0))return fail(h);
    h->phase="RX REPLENISH THRESHOLDS";
    if(!stage_write(h,BCM_MMIO,RX_STD_THRESH,RX_REPL_THRESH)||
       !replenish_lwm(h,chip_id,RX_STD_LWM,1)||
       !replenish_lwm(h,chip_id,RX_JUMBO_LWM,1))return fail(h);
    /* Both reference drivers configure HC while disabled, then enable
     * only after the host address and status format are set. The initial
     * idle gate above already refuses a running/reset coalescer. */
    h->phase="HOST COALESCING CONFIGURATION";
    if(!stage_write(h,BCM_MMIO,HC_MODE,0))return fail(h);
    for(unsigned i=0;i<sizeof(hc_params)/sizeof(hc_params[0]);i++)
        if(!stage_write(h,BCM_MMIO,hc_params[i].reg,hc_params[i].value))return fail(h);
    /* 5705+ has no legacy stats DMA block or interrupt-tick fields. */
    h->phase="HOST STATUS AND MAILBOXES";
    if(!stage_write(h,BCM_MMIO,0x3c38,0)||
       !stage_write(h,BCM_MMIO,0x3c3c,base+offsetof(struct bcm_dma,status))||
       !stage_write(h,BCM_MMIO,HC_MODE,HC_STATUS_32)||
       !stage_write(h,BCM_MMIO,RX_MB,0)||
       !stage_write(h,BCM_MMIO,TX_MB,0)||
       !stage_write(h,BCM_MMIO,RETURN_MB,0))return fail(h);
    h->tx=h->rx=h->ret=0;h->rx_published=0;h->state=BCM_HW_STAGED;return 1;
}
static int stage_expect(struct bcm_hw *h,enum bcm_space s,unsigned reg,uint32_t value){
    uint32_t actual;
    return h->io.quiescent(h->io.ctx)&&read_reg(h,s,reg,&actual)&&actual==value;
}
static int stage_rcb_expect(struct bcm_hw *h,enum bcm_space s,unsigned reg,
                            uint32_t base,uint32_t flags,uint32_t nic){
    return stage_expect(h,s,reg+8,flags)&&stage_expect(h,s,reg,0)&&
        stage_expect(h,s,reg+4,base)&&stage_expect(h,s,reg+12,nic);
}
/* Re-read every programmed host address and RCB before BME. An inactive
 * jumbo ring's NIC-local address is not a host DMA pointer and is not
 * used with its disable bit set, zero host addresses and zero producer.
 * No writes and no relaxation of active-ring or DMA address validation. */
static int verify_staged(struct bcm_hw *h,uint32_t chip){
    uint32_t base=h->rings.phys, status;
    if(h->state!=BCM_HW_STAGED||!h->rings.prepared||!h->io.quiescent(h->io.ctx))return 0;
    if(!stage_expect(h,BCM_MMIO,RX_JUMBO_FLAGS,DISABLED)||
       !stage_expect(h,BCM_MMIO,0x2440,0)||!stage_expect(h,BCM_MMIO,0x2444,0)||
       !stage_expect(h,BCM_MMIO,RX_JUMBO_MB,0)||
       !stage_rcb_expect(h,BCM_MMIO,RX_STD_RCB,base+offsetof(struct bcm_dma,rx),
                         BCM_STD_RCB_FLAGS,0x6000))return 0;
    for(unsigned i=0;i<SEND_RINGS;i++)
        if(!stage_rcb_expect(h,BCM_SRAM,TX_RCB+16*i,
             i?0:base+offsetof(struct bcm_dma,tx),i?DISABLED:BCM_TX_COUNT<<16,i?0:0x4000)||
           !stage_expect(h,BCM_MMIO,TX_MB+8*i,0))return 0;
    for(unsigned i=0;i<RETURN_RINGS;i++)
        if(!stage_rcb_expect(h,BCM_SRAM,RETURN_RCB+16*i,
             i?0:base+offsetof(struct bcm_dma,ret),(BCM_RX_COUNT<<16)|(i?DISABLED:0),0)||
           !stage_expect(h,BCM_MMIO,RETURN_MB+8*i,0))return 0;
    if(!stage_expect(h,BCM_MMIO,RX_STD_THRESH,RX_REPL_THRESH)||
       !replenish_lwm(h,chip,RX_STD_LWM,0)||
       !replenish_lwm(h,chip,RX_JUMBO_LWM,0))return 0;
    for(unsigned i=0;i<sizeof(hc_params)/sizeof(hc_params[0]);i++)
        if(!stage_expect(h,BCM_MMIO,hc_params[i].reg,hc_params[i].value))return 0;
    return stage_expect(h,BCM_MMIO,HC_MODE,HC_STATUS_32)&&
           stage_expect(h,BCM_MMIO,0x3c38,0)&&
           stage_expect(h,BCM_MMIO,0x3c3c,base+offsetof(struct bcm_dma,status))&&
           stage_expect(h,BCM_MMIO,RX_MB,0)&&
           h->io.quiescent(h->io.ctx)&&read_reg(h,BCM_MMIO,HC_STATUS,&status)&&!(status&HC_ERROR);
}
int bcm_hw_attach(struct bcm_hw *h,const uint8_t mac[6],struct network_link *link){
    uint32_t words[8];struct bcm_snapshot s;
    if(!h||h->state!=BCM_HW_STAGED)return 0;
    if(!h->io.ready(h->io.ctx)||!h->io.snapshot(h->io.ctx,words)||
       !bcm_legacy_status(words,&s)||s.rx_cons||s.tx_cons||s.ret_prod)return fail(h);
    h->state=BCM_HW_LIVE;
    if(!bcm_rings_link(&h->rings,mac,link))return fail(h);
    return 1;
}


/* BCM57765+/57785 single-queue lifecycle. Register values cross-checked
 * with TG3 and BGE blockinit/stop (attribution above). No interrupt-driven
 * service, jumbo, offloads, RSS or APE. PCI and reset are platform-owned. */
static int run_write(struct bcm_hw *h,const struct bcm_run_io *r,unsigned reg,uint32_t v){
    return r->owned(r->ctx)&&checked(h,BCM_MMIO,reg,v);
}
static int run_bits(struct bcm_hw *h,const struct bcm_run_io *r,unsigned reg,uint32_t bits){
    uint32_t v;
    return r->owned(r->ctx)&&read_reg(h,BCM_MMIO,reg,&v)&&run_write(h,r,reg,v|bits);
}
/* Both TG3 and BGE program descriptor resource watermarks even on
 * newer chips, but neither checks their echo. The build 59 BCM57785 B0
 * reads zero from the legacy low-water field. Preserve the reference
 * writes, allow only the exact B0 zero or requested value on these two
 * non-address registers, and require operational buffer manager status.
 * Other chips and all active MBUF watermarks remain exact-readback.
 * This does not infer that the registers are physically absent. */
#define BMAN_MODE 0x4400u
#define BMAN_STATUS 0x4404u
#define BMAN_CTRL_MASK 0x8000001fu
#define BMAN_START 0x12u
#define BMAN_FAULT 0x14u
#define FTQ_RESET 0x5c00u
static int pre_dma_owned(struct bcm_hw *h,const struct bcm_run_io *r){
    return r->owned(r->ctx)&&h->io.quiescent(h->io.ctx);
}
/* TG3 __tg3_set_mac_addr and BGE bge_blockinit write the MAC-octet
 * sum masked to ten bits; neither requires a stable readback.
 * Builds 62/63 observed 0x003f and 0x03bc on B0. Both are legal
 * seed values. The exact silicon update mechanism is unknown.
 * Write once and confirm a readable, in-range field, again before
 * BME. The seed is not an address or engine-control register. */
#define MAC_BACKOFF 0x438u
#define MAC_BACKOFF_MASK 0x3ffu
static int mac_backoff(struct bcm_hw *h,const struct bcm_run_io *r,
                       uint32_t seed,int write){
    uint32_t v;
    if(seed&~MAC_BACKOFF_MASK)return 0;
    if(!pre_dma_owned(h,r)||
       (write&&!h->io.write(h->io.ctx,BCM_MMIO,MAC_BACKOFF,seed))||
       !pre_dma_owned(h,r)||!read_reg(h,BCM_MMIO,MAC_BACKOFF,&v)||
       (v&~MAC_BACKOFF_MASK))return 0;
    return pre_dma_owned(h,r);
}
/* Queue controls are deliberately single-ring/legacy status. The ordering
 * is BGE blockinit: coalescer, RX completion/list placement, DMA, then
 * RX data completion/BD initiator/data initiator and TX queue engines.
 * TG3 SNDBDI_MODE and BGE SBDI_MODE are 0x1800 (SEND, not RX);
 * reset=1, enable=2, attention=4, TG3 multi-TXQ=0x20.
 * Build 64 B0 returned 0x12 for the enable-only write. Neither reference
 * defines 0x10 here. Treat it only as a B0 observed readback exception,
 * never write it, never accept other unknown or changed control bits.
 * RX 0x2400 has distinct 0x10 invalid-ring-size attention control. */
static const struct {unsigned reg;uint32_t mode;} queue_modes[]={
    {0x3c00,0x102},{0x3000,6},{0x2000,2},
    {0x2800,2},{0x2c00,2},{0x2400,2},{0x1c00,2},
    {0x1000,2},{0x0c00,2},{0x1800,2},{0x1400,2}
};
static uint32_t queue_mask(uint32_t chip,unsigned reg){
    return chip==0x57785100u&&reg==0x1800u?~UINT32_C(0x10):UINT32_MAX;
}
static int queue_expected(unsigned reg,uint32_t *mode){
    for(unsigned i=0;i<sizeof(queue_modes)/sizeof(queue_modes[0]);i++)
        if(queue_modes[i].reg==reg){*mode=queue_modes[i].mode;return 1;}
    return 0;
}
int bcm_hw_queue_mode_live(uint32_t chip,unsigned reg,uint32_t observed){
    uint32_t mode;
    return (chip==0x57785000u||chip==0x57785100u)&&
        queue_expected(reg,&mode)&&observed!=UINT32_MAX&&
        (observed&queue_mask(chip,reg))==mode;
}
/* Posted write flush, then bounded enable settling. All documented
 * controls and every other bit must match; only enable may lag. */
static int run_settle(struct bcm_hw *h,const struct bcm_run_io *r,
                      unsigned reg,uint32_t value,int wait_enable){
    uint32_t v;
    if(!r->owned(r->ctx)||!h->io.write(h->io.ctx,BCM_MMIO,reg,value)||
       !r->owned(r->ctx)||!read_reg(h,BCM_MMIO,reg,&v)||(v&1u))return 0;
    for(unsigned i=0;i<(wait_enable?200u:1u);i++){
        r->delay_us(r->ctx,100);
        if(!r->owned(r->ctx)||!read_reg(h,BCM_MMIO,reg,&v))return 0;
        v&=queue_mask(h->chip_id,reg);
        if(v==value)return 1;
        /* No tolerance for unexpected controls or an asserted reset.
         * Only the requested enable bit may lag before it becomes set. */
        if(!wait_enable||v!=(value&~2u))return 0;
    }
    return 0;
}
/* Default station/broadcast reception, no promiscuous/multicast hash.
 * TG3 disables rules 0/1 and clears 4..7 on 5705+; leave 2/3 alone
 * as in TG3. Rule enable is bit 31; zero is disabled. */
static const struct {unsigned reg;uint32_t v;} mac_config[]={
    {0x470,0},{0x474,0},{0x478,0},{0x47c,0},
    {0x480,0},{0x488,0},{0x4a0,0},{0x4a8,0},{0x4b0,0},{0x4b8,0},
    {0x43c,1518},{0x464,0x2620},{0x500,8},{0x2010,0x181},
    {0x2018,0x007bffff},{0x2014,1},{0xc0c,0x007bffff},{0xc08,3},{0x504,1}
};
/* Optional local statistics selection, not status-block addressing.
 * BGE requests 0x007bffff for both masks; TG3 requests 0xffffff
 * for send and preserves receive bits except clearing DACK_FIX.
 * Neither requires every requested optional counter bit to echo.
 * Allow unavailable requested bits, never unexpected enabled bits
 * (including receive DACK_FIX 0x40000). Keep statistics control
 * registers, classifier, sizes and all host DMA addresses exact.
 * Limit this policy to these two named register addresses. */
static int mac_config_check(struct bcm_hw *h,const struct bcm_run_io *r,
                            unsigned reg,uint32_t value,int write){
    uint32_t actual;
    if(reg!=0x2018u&&reg!=0xc0cu)
        return write?stage_write(h,BCM_MMIO,reg,value):
                     stage_expect(h,BCM_MMIO,reg,value);
    if(value!=0x007bffffu||!pre_dma_owned(h,r)||
       (write&&!h->io.write(h->io.ctx,BCM_MMIO,reg,value))||
       !pre_dma_owned(h,r)||!read_reg(h,BCM_MMIO,reg,&actual)||
       (actual&~value))return 0;
    return pre_dma_owned(h,r);
}
static int resource_watermark(struct bcm_hw *h,const struct bcm_run_io *r,
                              uint32_t chip,unsigned reg,uint32_t value){
    uint32_t observed;
    if(!pre_dma_owned(h,r)||!h->io.write(h->io.ctx,BCM_MMIO,reg,value)||
       !pre_dma_owned(h,r)||!read_reg(h,BCM_MMIO,reg,&observed))return 0;
    return observed==value||(chip==0x57785100u&&observed==0);
}
static int buffer_manager_ready(struct bcm_hw *h,const struct bcm_run_io *r){
    uint32_t v;
    return pre_dma_owned(h,r)&&read_reg(h,BCM_MMIO,BMAN_MODE,&v)&&
        (v&BMAN_CTRL_MASK)==BMAN_START&&
        pre_dma_owned(h,r)&&read_reg(h,BCM_MMIO,BMAN_STATUS,&v)&&!(v&BMAN_FAULT);
}
static int buffer_manager_start(struct bcm_hw *h,const struct bcm_run_io *r){
    uint32_t v;
    if(!pre_dma_owned(h,r)||!h->io.write(h->io.ctx,BCM_MMIO,BMAN_MODE,BMAN_START))return 0;
    /* 20 ms nominal; fewer polls also bound coarse PIT-backed delays. */
    for(unsigned i=0;i<200;i++){
        if(!pre_dma_owned(h,r)||!read_reg(h,BCM_MMIO,BMAN_MODE,&v))return 0;
        /* Poll the real enable only; other documented controls must
         * still match when the block is enabled. */
        if(v&2u)return (v&BMAN_CTRL_MASK)==BMAN_START&&
            pre_dma_owned(h,r)&&read_reg(h,BCM_MMIO,BMAN_STATUS,&v)&&!(v&BMAN_FAULT);
        if(v&1u)return 0;
        r->delay_us(r->ctx,100);
    }
    return 0;
}
static int ftq_reset(struct bcm_hw *h,const struct bcm_run_io *r){
    uint32_t v;
    /* BGE writes all ones followed by zero and polls zero with a
     * bounded delay. The assert is a reset command, not a readback. */
    if(!pre_dma_owned(h,r)||!h->io.write(h->io.ctx,BCM_MMIO,FTQ_RESET,UINT32_MAX)||
       !pre_dma_owned(h,r)||!h->io.write(h->io.ctx,BCM_MMIO,FTQ_RESET,0))return 0;
    /* 20 ms nominal; fewer polls also bound coarse PIT-backed delays. */
    for(unsigned i=0;i<200;i++){
        if(!pre_dma_owned(h,r)||!read_reg(h,BCM_MMIO,FTQ_RESET,&v))return 0;
        if(!v)return 1;
        r->delay_us(r->ctx,100);
    }
    return 0;
}
/* WDMA/RDMA have silicon-dependent readback fields. TG3/BGE define the
 * controls below; do not replay unclassified bits or treat a disabled
 * engine as enabled. Keep the existing attention, tag and burst settings. */
#define WDMA_MODE 0x4c00u
#define RDMA_MODE 0x4800u
#define DMA_RESET_ENABLE 3u
#define DMA_ATTENTION_MASK 0x3fcu
#define WDMA_CONTROLS 0xe00007ffu
#define RDMA_CONTROLS 0x39833bffu
#define WDMA_START 0x200003feu
#define RDMA_START 0x000303feu
static uint32_t dma_controls(unsigned reg){
    return reg==WDMA_MODE?WDMA_CONTROLS:RDMA_CONTROLS;
}
static int dma_start(struct bcm_hw *h,const struct bcm_run_io *r,unsigned reg,uint32_t v){
    uint32_t observed;
    if(!r->owned(r->ctx)||!h->io.write(h->io.ctx,BCM_MMIO,reg,v))return 0;
    /* Posted write flush, then settle as in TG3/BGE. Only compare the
     * documented mode fields, never accept a missing ENABLE or an active
     * RESET. A genuine 0x20a00000 start readback must still fail. */
    if(!r->owned(r->ctx)||!read_reg(h,BCM_MMIO,reg,&observed))return 0;
    r->delay_us(r->ctx,100);
    if(!r->owned(r->ctx)||!read_reg(h,BCM_MMIO,reg,&observed)||
       (observed&dma_controls(reg))!=v)return 0;
    return r->owned(r->ctx)&&read_reg(h,BCM_MMIO,reg+4,&observed)&&
           !(observed&DMA_ATTENTION_MASK);
}
static int dma_stop(struct bcm_hw *h,const struct bcm_run_io *r,unsigned reg,uint32_t v){
    uint32_t observed;
    /* BME has already been verified off. Stop only the known controls;
     * BGE/TG3 poll the enable bit, not the whole register word. */
    if(!r->owned(r->ctx)||!h->io.write(h->io.ctx,BCM_MMIO,reg,
           v&dma_controls(reg)&~DMA_RESET_ENABLE))return 0;
    for(unsigned i=0;i<100;i++){
        if(!r->owned(r->ctx)||!read_reg(h,BCM_MMIO,reg,&observed))return 0;
        if(!(observed&DMA_RESET_ENABLE))return 1;
        r->delay_us(r->ctx,100);
    }
    return 0;
}
/* After BME is off, clear queue mode without replaying silicon readback
 * or unexpected configuration. Only the old enable state may lag. */
static int queue_stop(struct bcm_hw *h,const struct bcm_run_io *r,
                      unsigned reg,uint32_t mode){
    uint32_t v,disabled=0;
    if(!r->owned(r->ctx)||!h->io.write(h->io.ctx,BCM_MMIO,reg,disabled))return 0;
    for(unsigned i=0;i<100;i++){
        if(!r->owned(r->ctx)||!read_reg(h,BCM_MMIO,reg,&v))return 0;
        v&=queue_mask(h->chip_id,reg);
        if(v==disabled)return 1;
        if(v!=mode&&v!=2u)return 0;
        r->delay_us(r->ctx,100);
    }
    return 0;
}
/* Fail closed: detach callbacks and disable bus mastering before touching
 * the engines. Never release the arena, including on successful stop. */
int bcm_hw_stop(struct bcm_hw *h,const struct bcm_run_io *r){
    if(!h||!r||!r->set_master||!r->owned||!r->delay_us)return 0;
    bcm_hw_quarantine(h);
    if(!r->set_master(r->ctx,0))return 0;
    if(!h->io.read||!h->io.write||!r->owned(r->ctx))return 0;
    uint32_t grc;
    if(!read_reg(h,BCM_MMIO,GRC_MODE,&grc))return 0;
    if(grc==BCM_GRC_LIVE_MODE&&!run_write(h,r,GRC_MODE,BCM_GRC_DMA_MODE))return 0;
    static const unsigned regs[]={0x468,0x45c,0x400,0x2c00,0x2000,0x2400,
        0x2800,0x3000,0x1400,0x1800,0x0c00,0x4800,0x1000,0x1c00,0x3c00,0x4c00};
    for(unsigned i=0;i<sizeof(regs)/sizeof(regs[0]);i++){
        uint32_t v,mask=regs[i]==0x400?0x00e00000u:2u;
        if(!r->owned(r->ctx)||!read_reg(h,BCM_MMIO,regs[i],&v))return 0;
        if(regs[i]==WDMA_MODE||regs[i]==RDMA_MODE){
            if(!dma_stop(h,r,regs[i],v))return 0;
            continue;
        }
        uint32_t mode;
        if(queue_expected(regs[i],&mode)){
            if(!queue_stop(h,r,regs[i],mode))return 0;
            continue;
        }
        if(!run_write(h,r,regs[i],v&~mask))return 0;
        r->delay_us(r->ctx,100);
        if(!read_reg(h,BCM_MMIO,regs[i],&v)||(v&mask))return 0;
    }
    return r->set_master(r->ctx,0);
}
int bcm_hw_start(struct bcm_hw *h,const struct bcm_hw_io *io,const struct bcm_run_io *r,
    volatile struct bcm_dma *d,uint64_t phys,uint32_t chip,const uint8_t mac[6],
    unsigned mbps,int full_duplex,struct network_link *link){
    if(!h||h->state!=BCM_HW_NEW||!io||!io->read||!io->write||!io->quiescent||
       !io->ready||!io->snapshot||!r||!r->owned||!r->set_master||!r->delay_us||
       !mac||!link||!d||!phys||(phys&4095u)||((uintptr_t)d&4095u)||
       phys>UINT64_C(0x100000000)-sizeof(*d)||(chip!=0x57785000u&&chip!=0x57785100u)||
       (mbps!=10&&mbps!=100&&mbps!=1000)||(mbps==1000&&!full_duplex)||
       (mac[0]&1u))return 0;
    unsigned any=0,seed=0;for(unsigned i=0;i<6;i++){any|=mac[i];seed+=mac[i];}
    unsigned bad_reg;uint32_t bad_value;
    if(!any||!io->quiescent(io->ctx)||!r->owned(r->ctx)||
       !bcm_dma_queues_idle(io->ctx,io->quiescent,io->read,&bad_reg,&bad_value))return fail(h);
    h->io=*io;h->chip_id=chip;h->phase="BUFFER MANAGER AND FTQ";
    /* No host DMA yet. Buffer manager and flow-through queues first. */
    static const struct {unsigned reg;uint32_t v;} init[]={
        {0x6800,BCM_GRC_DMA_MODE},{0x4410,0},{0x4414,0x2a},{0x4418,0xa0}
    };
    for(unsigned i=0;i<sizeof(init)/sizeof(init[0]);i++)
        if(!pre_dma_owned(h,r)||!run_write(h,r,init[i].reg,init[i].v))goto bad;
    h->phase="DMA RESOURCE WATERMARKS";
    if(!resource_watermark(h,r,chip,0x4434,5)||
       !resource_watermark(h,r,chip,0x4438,10))goto bad;
    h->phase="BUFFER MANAGER ENABLE AND STATUS";
    if(!buffer_manager_start(h,r))goto bad;
    h->phase="FTQ RESET COMPLETION";
    if(!ftq_reset(h,r))goto bad;
    h->phase="BCM57785 DMA WORKAROUNDS";
    if(chip==0x57785100u&&!run_bits(h,r,0x3668,0x00040000u))goto bad;
    if(!run_bits(h,r,0x4900,4))goto bad; /* RDMA FIFO overrun workaround */
    h->phase="RCB AND HOST STATUS STAGING";
    if(!bcm_hw_stage(h,io,d,phys,chip))goto bad;
    h->phase="MAC STATION ADDRESS";
    uint32_t mac_hi=((uint32_t)mac[0]<<8)|mac[1];
    uint32_t mac_lo=((uint32_t)mac[2]<<24)|((uint32_t)mac[3]<<16)|
                    ((uint32_t)mac[4]<<8)|mac[5];
    if(!stage_write(h,BCM_MMIO,0x410,mac_hi)||
       !stage_write(h,BCM_MMIO,0x414,mac_lo))goto bad;
    h->phase="MAC BACKOFF SEED";
    uint32_t backoff=seed&MAC_BACKOFF_MASK;
    if(!mac_backoff(h,r,backoff,1))goto bad;
    h->phase="MAC MTU AND CLASSIFIER";
    for(unsigned i=0;i<sizeof(mac_config)/sizeof(mac_config[0]);i++)
        if(!mac_config_check(h,r,mac_config[i].reg,mac_config[i].v,1))goto bad;
    /* The platform must certify the completed reset, all mapped RCBs,
     * disabled unused queues, mode and PCI configuration. Master enable
     * is deliberately after the complete staging and config readbacks. */
    h->phase="RCB AND STATUS FINAL VERIFICATION";
    if(!verify_staged(h,chip))goto bad;
    h->phase="MAC CONFIG FINAL VERIFICATION";
    if(!stage_expect(h,BCM_MMIO,0x410,mac_hi)||
       !stage_expect(h,BCM_MMIO,0x414,mac_lo)||
       !mac_backoff(h,r,backoff,0))goto bad;
    for(unsigned i=0;i<sizeof(mac_config)/sizeof(mac_config[0]);i++)
        if(!mac_config_check(h,r,mac_config[i].reg,mac_config[i].v,0))goto bad;
    h->phase="HOST STACK READY";
    if(!pre_dma_owned(h,r)||!run_write(h,r,GRC_MODE,BCM_GRC_LIVE_MODE)||
       !pre_dma_owned(h,r))goto bad;
    h->phase="PCI BUS MASTER ENABLE";
    uint32_t ftq;
    if(!buffer_manager_ready(h,r)||
       !pre_dma_owned(h,r)||!read_reg(h,BCM_MMIO,FTQ_RESET,&ftq)||ftq||
       !bcm_dma_queues_idle(io->ctx,io->quiescent,io->read,&bad_reg,&bad_value)||
       !r->set_master(r->ctx,1))goto bad;
    h->phase="HOST COALESCING AND RX PLACEMENT";
    if(!run_settle(h,r,0x3c00,0x102,1))goto bad;
    uint32_t hc_status;
    if(!r->owned(r->ctx)||!read_reg(h,BCM_MMIO,HC_STATUS,&hc_status)||(hc_status&HC_ERROR))goto bad;
    if(!run_settle(h,r,0x3000,6,1)||!run_settle(h,r,0x2000,2,1))goto bad;
    /* TG3 and BGE program MAC DMA/header paths before WDMA/RDMA.
     * TX/RX MAC mode enables and producer publication stay last. */
    uint32_t mode=0x00e04800u|(mbps==1000?8u:4u)|(full_duplex?0u:2u);
    h->phase="MAC DMA INTERFACE";
    if(!run_settle(h,r,0x400,mode,0))goto bad;
    h->phase="WRITE DMA MODE AND STATUS";
    if(!dma_start(h,r,WDMA_MODE,WDMA_START))goto bad;
    h->phase="READ DMA MODE AND STATUS";
    if(!dma_start(h,r,RDMA_MODE,RDMA_START))goto bad;
    h->phase="QUEUE ENGINES";
    for(unsigned i=3;i<sizeof(queue_modes)/sizeof(queue_modes[0]);i++){
        if(!run_settle(h,r,queue_modes[i].reg,queue_modes[i].mode,1))goto bad;
    }
    /* Documented RCB/invalid-size and receive completion attentions
     * must remain clear before the first producer publication. Do not
     * treat ordinary jumbo-needed/frame-too-big indications as RCB faults. */
    h->phase="RX QUEUE STATUS";
    static const struct {unsigned reg;uint32_t fault;} rx_faults[]={
        {0x2c04,4u},{0x2404,0x10u},{0x3004,4u}
    };
    for(unsigned i=0;i<sizeof(rx_faults)/sizeof(rx_faults[0]);i++)
        if(!r->owned(r->ctx)||!read_reg(h,BCM_MMIO,rx_faults[i].reg,&hc_status)||
           (hc_status&rx_faults[i].fault))goto bad;
    /* BGE/TG3 also define send BD selector and initiator error status,
     * and receive-list map-out-of-range. Check these before publication. */
    h->phase="TX AND CLASSIFIER QUEUE STATUS";
    static const struct {unsigned reg;uint32_t fault;} more_faults[]={
        {0x1404,4u},{0x1804,4u},{0x2004,8u}
    };
    for(unsigned i=0;i<sizeof(more_faults)/sizeof(more_faults[0]);i++)
        if(!r->owned(r->ctx)||!read_reg(h,BCM_MMIO,more_faults[i].reg,&hc_status)||
           (hc_status&more_faults[i].fault))goto bad;
    h->phase="MAC TX RX AND ATTACH";
    if(!run_settle(h,r,0x45c,0x102,1)||!run_settle(h,r,0x468,0x402,1)||
       !bcm_hw_attach(h,mac,link))goto bad;
    h->phase="LIVE";
    return 1;
bad:
    if(r->record_failure)r->record_failure(r->ctx);
    bcm_hw_stop(h,r);
    return 0;
}

/* TG3's periodic MAC statistics reads separate wire-side MAC activity
 * from host DMA indices. Never write counters, never use them as a DMA
 * safety proof; an unreadable counter is unavailable, not zero. */
void bcm_hw_mac_counters(struct bcm_hw *h,struct bcm_mac_counters *out){
    static const unsigned reg[BCM_MAC_COUNTER_COUNT]={
        0x86c,0x874,0x88c,0x894,0x898,0x224c,0x2250
    };
    if(!out)return;
    *out=(struct bcm_mac_counters){0};
    if(!h||h->state!=BCM_HW_LIVE||h->rings.fault)return;
    for(unsigned i=0;i<BCM_MAC_COUNTER_COUNT;i++){
        uint32_t v;
        if(!h->io.ready(h->io.ctx))return;
        if(read_reg(h,BCM_MMIO,reg[i],&v)){
            out->value[i]=v;out->valid|=1u<<i;
        }
    }
}
