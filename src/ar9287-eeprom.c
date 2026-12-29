/*	$OpenBSD: ar5008.c,v 1.71 2022/12/27 20:13:03 patrick Exp $	*/

/*-
 * Copyright (c) 2009 Damien Bergamini <damien.bergamini@free.fr>
 * Copyright (c) 2008-2009 Atheros Communications Inc.
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

/*	$OpenBSD: athn.c,v 1.113 2026/11/20 18:10:33 miod Exp $	*/

/*-
 * Copyright (c) 2009 Damien Bergamini <damien.bergamini@free.fr>
 * Copyright (c) 2008-2010 Atheros Communications Inc.
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

#include "ar9287-eeprom.h"

/* Adapted from OpenBSD athn_get_chipid, ar5008_read_eep_word and
 * ar5008_read_rom. No register writes, no RF or network activation. */
#define SREV 0x4020u
#define STATUS 0x407cu
#define EEPROM_OFFSET(word) (0x2000u+4u*(word))
#define EEPROM_BASE 128u
#define MAGIC 0xa55au
#define BUSY 0x10000u
#define BUSY_ACCESS 0x20000u
#define PROTECTED 0x40000u
#define ABSENT 0x80000u
static uint16_t swap16(uint16_t v){return (uint16_t)((v<<8)|(v>>8));}
int ar9287_revision(uint32_t srev,uint8_t *rev){
    if(!rev||srev==UINT32_MAX||(srev&255u)!=255u||
       ((srev&0xfffc0000u)>>12)!=0x180u||(srev&0x2000u)||
       ((srev>>8)&15u)>3)return 0;
    *rev=(uint8_t)((srev>>8)&15u);return 1;
}
/* Register definitions from athnreg.h / ar5008reg.h. No active
 * receiver, transmitter, PHY or interrupts may be present during
 * ownership handoff. Actual EEPROM I/O additionally requires BME off. */
enum ar9287_gate ar9287_idle_gate(uint32_t cmd,uint32_t rtc,uint32_t cr,
    uint32_t ier,uint32_t txe,uint32_t phy){
    if(cmd==UINT32_MAX||!(cmd&2u))return AR_GATE_PCI;
    if(rtc==UINT32_MAX||(rtc&15u)!=2u)return AR_GATE_ASLEEP;
    if(cr==UINT32_MAX||ier==UINT32_MAX||txe==UINT32_MAX||phy==UINT32_MAX||
       (cr&4u)||(ier&1u)||(txe&0x3ffu)||phy!=0)return AR_GATE_ACTIVE;
    return AR_GATE_OK;
}
enum ar9287_gate ar9287_rom_gate(uint32_t cmd,uint32_t rtc,uint32_t cr,
    uint32_t ier,uint32_t txe,uint32_t phy){
    if(cmd==UINT32_MAX||!(cmd&2u))return AR_GATE_PCI;
    if(cmd&4u)return AR_GATE_MASTER;
    return ar9287_idle_gate(cmd,rtc,cr,ier,txe,phy);
}
/* No new bus master transactions may be initiated. Require device engines
 * idle before any change, and a bounded, stable PCIe transaction drain
 * both before and after clearing the command bit. */
enum ar9287_gate ar9287_dma_handoff(const struct ar9287_handoff_io *o,int *disabled){
    if(!disabled)return AR_GATE_PCI;
    *disabled=0;
    if(!o||!o->idle||!o->command||!o->clear_master||!o->pending||!o->wait)
        return AR_GATE_PCI;
    uint16_t original,actual;
    if(!o->command(o->ctx,&original)||original==UINT16_MAX||!(original&2u))
        return AR_GATE_PCI;
    for(unsigned phase=0;phase<2;phase++){
        unsigned quiet=0;
        uint16_t expected=phase?(uint16_t)(original&~4u):original;
        for(unsigned i=0;i<25;i++){
            if(!o->command(o->ctx,&actual)||actual!=expected)return AR_GATE_PCI;
            enum ar9287_gate g=o->idle(o->ctx);
            if(g!=AR_GATE_OK)return g;
            int pending=o->pending(o->ctx);
            if(pending<0)return AR_GATE_PCIE;
            quiet=pending?0:quiet+1;
            if(quiet==2)break;
            if(!o->wait(o->ctx))return AR_GATE_TIMEOUT;
        }
        if(quiet!=2)return AR_GATE_DRAIN;
        if(!phase&&(original&4u)){
            if(!o->clear_master(o->ctx,original))return AR_GATE_DMA_DISABLE;
            if(!o->command(o->ctx,&actual)||actual!=(uint16_t)(original&~4u))
                return AR_GATE_DMA_DISABLE;
            *disabled=1;
        }
    }
    return AR_GATE_OK;
}
static int rd(const struct ar9287_rom_io *o,unsigned r,uint32_t *v){
    return o->safe(o->ctx)&&o->read(o->ctx,r,v)&&*v!=UINT32_MAX;
}
static int word(const struct ar9287_rom_io *o,unsigned addr,uint16_t *v){
    uint32_t r;
    /* The aperture value is unspecified; only the subsequent status
     * register contains valid EEPROM data. */
    if(!o->safe(o->ctx)||!o->read(o->ctx,EEPROM_OFFSET(addr),&r))return 0;
    for(unsigned i=0;i<1000;i++){
        if(!rd(o,STATUS,&r)||(r&ABSENT))return 0;
        if(!(r&(BUSY|BUSY_ACCESS|PROTECTED))){*v=(uint16_t)r;return 1;}
        o->delay_us(o->ctx,10);
    }
    return 0;
}
static uint8_t byte(const struct ar9287_rom *r,unsigned i){
    return (uint8_t)(r->words[i/2]>>(8*(i%2)));
}
static uint16_t numeric(const struct ar9287_rom *r,unsigned i){
    /* OpenBSD swaps multi-byte fields a second time for non-native ROM. */
    return r->swapped?swap16(r->words[i]):r->words[i];
}
int ar9287_read_rom(struct ar9287_rom *r,const struct ar9287_rom_io *o,uint32_t id){
    if(!r||r->valid||r->fault)return 0;
    r->fault=1;
    uint32_t srev;uint16_t magic,sum=0;
    if(id!=0x002e168cu||!o||!o->read||!o->delay_us||!o->safe||
       !rd(o,SREV,&srev)||!ar9287_revision(srev,&r->revision)||
       !word(o,0,&magic)||(magic!=MAGIC&&magic!=swap16(MAGIC)))return 0;
    r->swapped=magic!=MAGIC;
    for(unsigned i=0;i<AR9287_ROM_WORDS;i++){
        uint16_t v;
        if(!word(o,EEPROM_BASE+i,&v))return 0;
        r->words[i]=r->swapped?swap16(v):v;
        sum^=r->words[i];
    }
    if(sum!=0xffffu)return 0;
    r->length=numeric(r,0);r->version=numeric(r,2);
    if(r->length<64||r->length>727||(r->version>>12)!=0xe)return 0;
    r->regulatory[0]=numeric(r,4);r->regulatory[1]=numeric(r,5);
    unsigned any=0;
    for(unsigned i=0;i<6;i++){r->mac[i]=byte(r,12+i);any|=r->mac[i];}
    r->rx_mask=byte(r,18);r->tx_mask=byte(r,19);
    if(!any||(r->mac[0]&1u)||!r->rx_mask||r->rx_mask>3||
       !r->tx_mask||r->tx_mask>3||!o->safe(o->ctx))return 0;
    r->fault=0;r->valid=1;return 1;
}
