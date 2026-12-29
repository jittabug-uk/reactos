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

#include "bcm57785-reset.h"

/* Narrow adaptation of OpenBSD bge_attach/bge_reset for the BCM57765
 * silicon family used by BCM57785. PCI state/ownership are platform
 * responsibilities. No DMA, MAC enable, PHY or APE operations here. */
#define NVRAM_ARB 0x7020u
#define NVRAM_SET1 2u
#define NVRAM_GNT1 0x200u
#define FW_MAILBOX 0xb50u
#define FW_MAGIC 0x4b657654u
#define FASTBOOT_PC 0x6894u
#define MISC_CFG 0x6804u
#define MISC_CFG_CORE_RESET 0x00000001u
#define MISC_CFG_PRESCALER 0x000000feu
#define MISC_CFG_EPHY_IDDQ 0x00200000u
#define MISC_CFG_KEEP_GPHY_POWER 0x04000000u
#define MISC_CFG_NO_PCIE_RETRAIN 0x20000000u
#define MISC_CFG_66MHZ 0x82u
#define MARB_MODE 0x4000u
#define MODE_CTL 0x6800u

int bcm57785_chip_id(uint32_t misc,uint32_t prod,uint32_t *chip){
    if(!chip||misc==UINT32_MAX||((misc>>28)&15u)!=15u)return 0;
    if(prod!=0x57785000u&&prod!=0x57785100u)return 0;
    *chip=prod;return 1;
}
static int rd(const struct bcm_reset_io *o,enum bcm_space s,unsigned r,uint32_t *v){
    return o->safe(o->ctx)&&o->read(o->ctx,s,r,v)&&*v!=UINT32_MAX;
}
static int wr(const struct bcm_reset_io *o,enum bcm_space s,unsigned r,uint32_t v){
    return o->safe(o->ctx)&&o->write(o->ctx,s,r,v);
}
static int checked(const struct bcm_reset_io *o,enum bcm_space s,unsigned r,uint32_t v){
    uint32_t observed;
    return wr(o,s,r,v)&&rd(o,s,r,&observed)&&observed==v;
}
/* TG3 v6.12 tg3_chip_reset and OpenBSD bge_reset both arm bit 29
 * before the global reset command. The full register contains other
 * fields; its readback is not a mirror of the write. Validate the named
 * control fields, including reset deasserted, and never copy unclassified
 * readback bits into the reset command. Build 57 B0 returned 0x20080000,
 * with unclassified bit 19 set; neither reference defines that bit here.
 * Do not infer its meaning or require it to be clear. */
static int arm_reset(const struct bcm_reset_io *o){
    const uint32_t control=MISC_CFG_NO_PCIE_RETRAIN|MISC_CFG_CORE_RESET|
        MISC_CFG_PRESCALER|MISC_CFG_EPHY_IDDQ|MISC_CFG_KEEP_GPHY_POWER;
    uint32_t observed;
    return wr(o,BCM_MMIO,MISC_CFG,MISC_CFG_NO_PCIE_RETRAIN)&&
        rd(o,BCM_MMIO,MISC_CFG,&observed)&&
        (observed&control)==MISC_CFG_NO_PCIE_RETRAIN;
}
const char *bcm_reset_phase_name(enum bcm_reset_phase phase){
    switch(phase){
    case BCM_RESET_PREFLIGHT:return "PREFLIGHT";
    case BCM_RESET_NVRAM:return "NVRAM ARBITRATION";
    case BCM_RESET_FASTBOOT:return "FASTBOOT CLEAR";
    case BCM_RESET_MAILBOX:return "FIRMWARE MAILBOX WRITE";
    case BCM_RESET_ARM:return "PRE-RESET CONTROL READBACK";
    case BCM_RESET_COMMAND:return "GLOBAL RESET COMMAND";
    case BCM_RESET_RESTORE:return "PCI RESTORATION";
    case BCM_RESET_ARBITER:return "MEMORY ARBITER ENABLE";
    case BCM_RESET_ENDIAN:return "ENDIAN MODE";
    case BCM_RESET_HANDSHAKE:return "FIRMWARE COMPLEMENT HANDSHAKE";
    case BCM_RESET_COMPLETE:return "RESET COMPLETE";
    default:return "UNKNOWN";
    }
}
int bcm57785_reset(struct bcm_reset *h,const struct bcm_reset_io *o,uint32_t chip){
    if(!h||h->state!=BCM_RESET_NEW)return 0;
    h->state=BCM_RESET_FAULT;h->phase=BCM_RESET_PREFLIGHT;
    if(!o||!o->read||!o->write||!o->delay_us||!o->prepared||
       !o->restore||!o->safe||(chip!=0x57785000u&&chip!=0x57785100u)||
       !o->prepared(o->ctx)||!o->safe(o->ctx))return 0;
    uint32_t v;unsigned i;
    /* Request NVRAM semaphore, fail closed rather than resetting without it.
     * The platform owns cleanup if the transaction fails or reset is uncertain. */
    h->phase=BCM_RESET_NVRAM;
    if(!rd(o,BCM_MMIO,NVRAM_ARB,&v)||(v&0x2200u)||
       !wr(o,BCM_MMIO,NVRAM_ARB,NVRAM_SET1))return 0;
    for(i=0;i<8000;i++){
        if(!rd(o,BCM_MMIO,NVRAM_ARB,&v))return 0;
        if(v&NVRAM_GNT1)break;
        o->delay_us(o->ctx,20);
    }
    if(i==8000)return 0;
    h->phase=BCM_RESET_FASTBOOT;
    if(!checked(o,BCM_MMIO,FASTBOOT_PC,0))return 0;
    h->phase=BCM_RESET_MAILBOX;
    if(!checked(o,BCM_SRAM,FW_MAILBOX,FW_MAGIC))return 0;
    h->phase=BCM_RESET_ARM;
    if(!arm_reset(o))return 0;
    /* Global reset may invalidate PCI state and MMIO; do NOT read back
     * this write. Wait 100 ms before attempting PCI restoration. */
    h->phase=BCM_RESET_COMMAND;
    if(!wr(o,BCM_MMIO,MISC_CFG,MISC_CFG_NO_PCIE_RETRAIN|MISC_CFG_66MHZ|MISC_CFG_CORE_RESET))return 0;
    o->delay_us(o->ctx,100000);
    h->phase=BCM_RESET_RESTORE;
    if(!o->restore(o->ctx)||!o->safe(o->ctx))return 0;
    h->phase=BCM_RESET_ARBITER;
    if(!checked(o,BCM_MMIO,MARB_MODE,2))return 0;
    h->phase=BCM_RESET_ENDIAN;
    if(!checked(o,BCM_MMIO,MODE_CTL,0x34u))return 0;
    h->phase=BCM_RESET_HANDSHAKE;
    for(i=0;i<1000000;i++){
        if(!rd(o,BCM_SRAM,FW_MAILBOX,&v))return 0;
        if(v==~FW_MAGIC)break;
        o->delay_us(o->ctx,10);
    }
    if(i==1000000)return 0;
    if(chip==0x57785000u)o->delay_us(o->ctx,10000);
    if(!o->safe(o->ctx))return 0;
    h->state=BCM_RESET_READY;h->phase=BCM_RESET_COMPLETE;return 1;
}

