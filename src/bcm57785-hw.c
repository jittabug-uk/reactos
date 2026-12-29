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
#define HC_RESET_ENABLE 3u
#define HC_STATUS_MASK 0x180u
#define HC_STATUS_32 0x100u
#define RX_JUMBO_FLAGS 0x2448u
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
    h->io=*io;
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
    for(unsigned i=0;i<SEND_RINGS;i++)
        if(!rcb(h,BCM_SRAM,TX_RCB+16*i,0,DISABLED,0))return fail(h);
    for(unsigned i=0;i<RETURN_RINGS;i++)
        if(!rcb(h,BCM_SRAM,RETURN_RCB+16*i,0,(BCM_RX_COUNT<<16)|DISABLED,0)||
           !stage_write(h,BCM_MMIO,RETURN_MB+8*i,0))return fail(h);
    if(!stage_write(h,BCM_MMIO,RX_JUMBO_FLAGS,jumbo|DISABLED|1u)||
       !rcb(h,BCM_MMIO,RX_STD_RCB,base+offsetof(struct bcm_dma,rx),(BCM_RX_COUNT<<16)|(1518u<<2),0x6000)||
       !rcb(h,BCM_SRAM,TX_RCB,base+offsetof(struct bcm_dma,tx),BCM_TX_COUNT<<16,0x4000)||
       !rcb(h,BCM_SRAM,RETURN_RCB,base+offsetof(struct bcm_dma,ret),BCM_RX_COUNT<<16,0)||
       !stage_write(h,BCM_MMIO,0x2c18,8)||
       !stage_write(h,BCM_MMIO,0x2d00,4)||
       !stage_write(h,BCM_MMIO,0x2d04,4)||
       !stage_write(h,BCM_MMIO,0x3c08,150)||
       !stage_write(h,BCM_MMIO,0x3c0c,300)||
       !stage_write(h,BCM_MMIO,0x3c10,64)||
       !stage_write(h,BCM_MMIO,0x3c14,8)||
       !stage_write(h,BCM_MMIO,0x3c20,0)||
       !stage_write(h,BCM_MMIO,0x3c24,0)||
       !stage_write(h,BCM_MMIO,HC_MODE,(hc&~HC_STATUS_MASK)|HC_STATUS_32)||
       !stage_write(h,BCM_MMIO,0x3c38,0)||
       !stage_write(h,BCM_MMIO,0x3c3c,base+offsetof(struct bcm_dma,status))||
       !stage_write(h,BCM_MMIO,RX_MB,0)||
       !stage_write(h,BCM_MMIO,TX_MB,0)||
       !stage_write(h,BCM_MMIO,RETURN_MB,0))return fail(h);
    h->tx=h->rx=h->ret=0;h->rx_published=0;h->state=BCM_HW_STAGED;return 1;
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

