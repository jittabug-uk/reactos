/*	$OpenBSD: ar9287reg.h,v 1.6 2019/03/29 11:04:40 stsp Exp $	*/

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

/* Descriptor format and initialization data adapted from OpenBSD
 * ar5008reg.h/ar5008.c and ar9287.c/ar9287reg.h. Ninja's finite RX burst,
 * bounds checks and beacon parser are independent implementations. */
#include "ar9287-scan.h"
#include "ar9287-ini-data.h"
#include <stddef.h>
_Static_assert(sizeof(struct ar9287_rx_desc)==64,"AR9002 descriptor size");
_Static_assert(offsetof(struct ar9287_rx_desc,status[8])==48,"AR9002 completion word");
static void zero(void *p,unsigned n){uint8_t *d=p;while(n--)*d++=0;}
static void copy(void *p,const void *q,unsigned n){uint8_t *d=p;const uint8_t *s=q;while(n--)*d++=*s++;}
static int equal(const uint8_t *a,const uint8_t *b,unsigned n){while(n--)if(*a++!=*b++)return 0;return 1;}
static uint32_t le32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static unsigned le16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static int page32(uint64_t p){return p>=0x100000u&&p<=UINT64_C(0xfffff000)&&!(p&4095u);}
static int plan_valid(const struct ar9287_rx_burst *b){
    if(!b||!b->count||b->count>AR9287_RX_MAX||!page32(b->desc_phys))return 0;
    for(unsigned i=0;i<b->count;i++){
        if(!page32(b->buf_phys[i])||b->buf_phys[i]==b->desc_phys)return 0;
        for(unsigned j=0;j<i;j++)if(b->buf_phys[i]==b->buf_phys[j])return 0;
    }
    return 1;
}
int ar9287_rx_prepare(struct ar9287_rx_burst *out,struct ar9287_rx_desc *d,
                     uint64_t base,const uint64_t *buffers,unsigned n){
    struct ar9287_rx_burst b={0};
    if(!out||!d||!buffers||!n||n>AR9287_RX_MAX||!page32(base))return 0;
    b.count=n;b.desc_phys=(uint32_t)base;
    for(unsigned i=0;i<n;i++){
        if(!page32(buffers[i]))return 0;
        b.buf_phys[i]=(uint32_t)buffers[i];
    }
    if(!plan_valid(&b))return 0;
    for(unsigned i=0;i<n;i++){
        zero(&d[i],sizeof(d[i]));
        d[i].link=i+1<n?b.desc_phys+(i+1)*64u:0;
        d[i].data=b.buf_phys[i];
        d[i].ctl1=AR9287_RX_BYTES;
    }
    *out=b;return 1;
}
/* IEEE 802.11 FCS, reflected CRC-32 (Ethernet polynomial). */
static uint32_t fcs(const uint8_t *p,unsigned n){
    uint32_t c=UINT32_MAX;
    while(n--){c^=*p++;for(unsigned i=0;i<8;i++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}
    return ~c;
}
static int mac_valid(const uint8_t *p){
    unsigned a=0;
    if(p[0]&1u)return 0;
    for(unsigned i=0;i<6;i++)a|=p[i];
    return a!=0;
}
/* Minimal RSN structure validation, not a cipher/authentication promise. */
static int rsn_ok(const uint8_t *p,unsigned n){
    if(n<18||le16(p)!=1)return 0;
    unsigned pos=6,k=le16(p+pos);pos+=2;
    if(!k||k>(n-pos)/4)return 0;
    pos+=4*k;
    if(n-pos<2)return 0;
    k=le16(p+pos);pos+=2;
    if(!k||k>(n-pos)/4)return 0;
    pos+=4*k;
    if(pos==n)return 1;
    if(n-pos<2)return 0;
    pos+=2; /* RSN capabilities */
    if(pos==n)return 1;
    if(n-pos<2)return 0;
    k=le16(p+pos);pos+=2;
    if(k>(n-pos)/16)return 0;
    pos+=16*k;
    return n==pos||n-pos==4; /* optional group management cipher */
}
int ar9287_beacon_parse(const uint8_t *p,unsigned n,unsigned channel,unsigned rssi,struct ar9287_ap *out){
    if(!p||!out||n<42||n>AR9287_RX_BYTES||channel<1||channel>13||rssi>255||
       p[0]!=0x80||(p[1]&0xc7u)||(p[22]&15u)||
       !mac_valid(p+16)||!mac_valid(p+10)||!equal(p+10,p+16,6))return 0;
    n-=4;
    if(fcs(p,n)!=le32(p+n))return 0;
    unsigned cap=le16(p+34);
    if(!(cap&1u)||(cap&2u))return 0; /* infrastructure beacon only */
    struct ar9287_ap a={0};
    copy(a.bssid,p+16,6);a.channel=(uint8_t)channel;a.rssi=(uint8_t)rssi;
    if(cap&0x10u)a.security|=AR9287_PRIVACY;
    unsigned ssid=0,ds=0,ht=0;
    for(unsigned pos=36;pos<n;){
        if(n-pos<2)return 0;
        unsigned id=p[pos++],len=p[pos++];
        if(len>n-pos)return 0;
        const uint8_t *v=p+pos;
        if(id==0){
            if(ssid||len>AR9287_SSID_MAX)return 0;
            ssid=1;a.ssid_len=(uint8_t)len;copy(a.ssid,v,len);
        }else if(id==3){
            if(ds||len!=1||v[0]!=channel)return 0;
            ds=1;
        }else if(id==61){
            if(ht||len!=22||v[0]!=channel)return 0;
            ht=1;
        }else if(id==48){
            if((a.security&AR9287_RSN)||!rsn_ok(v,len))return 0;
            a.security|=AR9287_RSN;
        }else if(id==221&&len>=4&&v[0]==0&&v[1]==0x50&&v[2]==0xf2&&v[3]==1){
            /* WPA vendor IE uses same version/cipher/AKM prefix. */
            if((a.security&AR9287_WPA)||!rsn_ok(v+4,len-4))return 0;
            a.security|=AR9287_WPA;
        }
        pos+=len;
    }
    if(!ssid||((a.security&(AR9287_RSN|AR9287_WPA))&&!(cap&0x10u)))return 0;
    *out=a;return 1;
}
static void add_ap(struct ar9287_scan_result *r,const struct ar9287_ap *a){
    for(unsigned i=0;i<r->count;i++){
        struct ar9287_ap *old=&r->aps[i];
        if(old->channel!=a->channel||!equal(old->bssid,a->bssid,6))continue;
        /* Preserve non-hidden SSID if a later beacon hides it. */
        if(a->ssid_len||!old->ssid_len){old->ssid_len=a->ssid_len;copy(old->ssid,a->ssid,a->ssid_len);}
        old->rssi=a->rssi;old->security=a->security;r->accepted++;return;
    }
    if(r->count==AR9287_AP_MAX){r->full++;return;}
    r->aps[r->count++]=*a;r->accepted++;
}
int ar9287_rx_collect(const struct ar9287_rx_burst *b,const struct ar9287_rx_desc *d,
                     const uint8_t *const *buf,unsigned channel,struct ar9287_scan_result *r){
    if(!plan_valid(b)||!d||!buf||!r||r->count>AR9287_AP_MAX||channel<1||channel>13)return 0;
    /* Preflight immutable words and require ordered completions. Caller
     * must quarantine on corruption; no descriptor or buffer is recycled. */
    unsigned hole=0;
    for(unsigned i=0;i<b->count;i++){
        if(!buf[i]||d[i].link!=(i+1<b->count?b->desc_phys+64*(i+1):0)||
           d[i].data!=b->buf_phys[i]||d[i].ctl0||d[i].ctl1!=AR9287_RX_BYTES)return 0;
        if(!(d[i].status[8]&1u))hole=1;
        else if(hole)return 0;
    }
    int split=0;
    for(unsigned i=0;i<b->count&&(d[i].status[8]&1u);i++){
        uint32_t s=d[i].status[8],l=d[i].status[1];
        unsigned more=!!(l&0x1000u),len=l&0xfffu;
        struct ar9287_ap a;
        if(split||more||!(s&2u)||(s&0xc004007cu)||len>AR9287_RX_BYTES||
           !ar9287_beacon_parse(buf[i],len,channel,d[i].status[4]>>24,&a))r->dropped++;
        else add_ap(r,&a);
        split=more;
    }
    return 1;
}

static uint8_t rb(const struct ar9287_rom *r,unsigned i){return (uint8_t)(r->words[i/2]>>(8*(i%2)));}
static uint16_t r16(const struct ar9287_rom *r,unsigned i){
    uint16_t v=(uint16_t)(rb(r,i)|(uint16_t)rb(r,i+1)<<8);
    return r->swapped?(uint16_t)((v<<8)|(v>>8)):v;
}
static uint32_t r32(const struct ar9287_rom *r,unsigned i){
    uint32_t v=rb(r,i)|(uint32_t)rb(r,i+1)<<8|(uint32_t)rb(r,i+2)<<16|(uint32_t)rb(r,i+3)<<24;
    if(r->swapped)v=(v>>24)|((v>>8)&0xff00u)|((v<<8)&0xff0000u)|(v<<24);
    return v;
}
static void setting(struct ar9287_board *b,unsigned reg,uint32_t mask,uint32_t v,unsigned delay){
    b->settings[b->count++]=(struct ar9287_reg_setting){(uint16_t)reg,(uint16_t)delay,mask,v&mask};
}
int ar9287_board_decode(const struct ar9287_rom *r,struct ar9287_board *out){
    if(!r||!out||!r->valid||r->fault||r->revision>3||
       (r->length!=726&&r->length!=727)||(r->version>>12)!=0xe||!(rb(r,6)&2u)||
       !r->rx_mask||r->rx_mask>3||!r->tx_mask||r->tx_mask>3)return 0;
    struct ar9287_board b={0};
    b.flags=rb(r,6);b.rf_silent=r16(r,20);b.open_loop=rb(r,31);
    b.rx_mask=r->rx_mask;b.tx_mask=r->tx_mask;b.reg_domain[0]=r->regulatory[0];b.reg_domain[1]=r->regulatory[1];
    /* Base 64 + customer data 32, then 99-byte modal header. */
    const unsigned m=96;
    b.modal_version=rb(r,m+42);
    b.noise[0]=(int8_t)rb(r,m+24);b.noise[1]=(int8_t)rb(r,m+25);
    unsigned prev=0,used=0;
    for(unsigned i=0;i<3;i++){
        unsigned p=rb(r,195+i);b.pier[i]=(uint8_t)p;
        if(p==255){used=1;continue;}
        if(used||p<112||p>184||p<=prev)return 0;
        prev=p;
    }
    if(!prev)return 0;
    setting(&b,0x9964,UINT32_MAX,r32(r,m+8),0);
    for(unsigned i=0;i<2;i++){
        unsigned off=i*0x1000;
        setting(&b,0x9960+off,UINT32_MAX,r32(r,m+4*i),0);
        setting(&b,0x9920+off,0x7ff,((uint32_t)rb(r,m+28+i)&63u)<<5|(rb(r,m+30+i)&31u),0);
        setting(&b,0xa20c+off,0x1f03f,((uint32_t)rb(r,m+39+i)&31u)<<12|(rb(r,m+37+i)&63u),0);
        setting(&b,0x9848+off,0x1fff80,((uint32_t)rb(r,m+17+i)&127u)<<14|((uint32_t)rb(r,m+15+i)&127u)<<7,0);
    }
    setting(&b,0x9844,0x3f80,(uint32_t)rb(r,m+14)<<7,0);
    setting(&b,0x9850,0xff,rb(r,m+19),0);
    uint32_t end=rb(r,m+20),on=rb(r,m+22);
    setting(&b,0x9834,UINT32_MAX,end<<24|end<<16|on<<8|on,0);
    setting(&b,0x9828,0xff0000,(uint32_t)rb(r,m+21)<<16,0);
    setting(&b,0x9864,0xff000,(uint32_t)rb(r,m+23)<<12,0);
    setting(&b,0x99b8,0xff,rb(r,m+23),0);
    uint32_t analog=0;
    for(unsigned i=0;i<6;i++){
        unsigned v=rb(r,m+43+i);if(v>7)return 0;
        analog|=(uint32_t)v<<(29-3*i);
    }
    setting(&b,0x7808,0xffffc000,analog,100);
    setting(&b,0x785c,0xffffc000,analog,100);
    setting(&b,0x9824,0xffff,rb(r,m+34)|(uint32_t)rb(r,m+35)<<8,0);
    if(rb(r,m+33)>3)return 0;
    setting(&b,0x78b4,0xc0000000,(uint32_t)rb(r,m+33)<<30,100);
    b.valid=1;*out=b;return 1;
}
#define LEN(a) (sizeof(a)/sizeof((a)[0]))
_Static_assert(LEN(ar9287_1_1_regs)==LEN(ar9287_1_1_vals_2g20),"mode tables");
_Static_assert(LEN(ar9287_1_1_cm_regs)==LEN(ar9287_1_1_cm_vals),"common tables");
_Static_assert(LEN(ar9287_1_1_rx_gain_regs)==LEN(ar9287_1_1_rx_gain_vals_2g),"gain tables");
unsigned ar9287_ini_count(void){return LEN(ar9287_1_1_regs)+LEN(ar9287_1_1_cm_regs)+LEN(ar9287_1_1_rx_gain_regs);}
int ar9287_ini_setting(unsigned i,struct ar9287_reg_setting *out){
    if(!out)return 0;
    uint16_t reg;uint32_t value;
    if(i<LEN(ar9287_1_1_regs)){reg=ar9287_1_1_regs[i];value=ar9287_1_1_vals_2g20[i];}
    else if((i-=LEN(ar9287_1_1_regs))<LEN(ar9287_1_1_cm_regs)){reg=ar9287_1_1_cm_regs[i];value=ar9287_1_1_cm_vals[i];}
    else if((i-=LEN(ar9287_1_1_cm_regs))<LEN(ar9287_1_1_rx_gain_regs)){reg=ar9287_1_1_rx_gain_regs[i];value=ar9287_1_1_rx_gain_vals_2g[i];}
    else return 0;
    *out=(struct ar9287_reg_setting){reg,(reg>=0x7800&&reg<=0x78b4)?100:0,UINT32_MAX,value};return 1;
}

/* OpenBSD ar5008/athn: AR9287 has 11 GPIOs. The input bit is in
 * GPIO_IN_OUT[11 + pin], with polarity specified by EEPROM rfSilent.
 * Do not change GPIO direction (or radio state) merely to inspect it. */
static int radio_read(const struct ar9287_radio_io *o,unsigned reg,uint32_t *v){
    return o->safe(o->ctx)&&o->read(o->ctx,reg,v)&&*v!=UINT32_MAX;
}
enum ar9287_radio_state ar9287_radio_sample(const struct ar9287_rom *r,
    const struct ar9287_radio_io *o,struct ar9287_radio_status *out){
    if(!out)return AR_RADIO_UNKNOWN;
    struct ar9287_radio_status result={0};
    if(!r||!r->valid||r->fault||r->revision>3||r->length<64||(r->version>>12)!=0xe)goto done;
    result.config=r16(r,20);
    if(result.config==UINT16_MAX)goto done;
    if(!(result.config&1u)){result.state=AR_RADIO_UNWIRED;goto done;}
    result.pin=(result.config>>2)&7u;
    result.active_low=!!(result.config&2u);
    if(!o||!o->safe||!o->read||!o->wait)goto done;
    unsigned seen=0,shift=2u*result.pin;
    for(unsigned i=0;i<3;i++){
        uint32_t oe,v,after;
        if(!radio_read(o,0x404c,&oe)||(oe&(3u<<shift))||
           !radio_read(o,0x4048,&v)||!radio_read(o,0x404c,&after)||
           (after&(3u<<shift))||!o->safe(o->ctx))goto done;
        unsigned level=(v>>(11u+result.pin))&1u;
        if(i&&level!=seen)goto done;
        seen=level;
        if(i<2&&!o->wait(o->ctx))goto done;
    }
    result.state=(seen^result.active_low)?AR_RADIO_ON:AR_RADIO_OFF;
done:
    *out=result;return result.state;
}

/* Candidate passive survey only. Calibration piers are not regulatory
 * permission. Restrict candidates to calibrated centres 1..13; no
 * channel may be programmed until regulatory and platform gates exist. */
int ar9287_survey_plan(const struct ar9287_rom *rom,struct ar9287_survey *out){
    if(!out)return 0;
    struct ar9287_survey plan={0};struct ar9287_board board;
    if(!ar9287_board_decode(rom,&board)){*out=plan;return 0;}
    unsigned low=board.pier[0],high=low;
    for(unsigned i=1;i<3&&board.pier[i]!=255;i++)high=board.pier[i];
    for(unsigned ch=1;ch<=13;ch++){
        unsigned freq=2412+5*(ch-1);
        if(freq>=2300+low&&freq<=2300+high){
            plan.channel[plan.count]=(uint8_t)ch;plan.mhz[plan.count++]=(uint16_t)freq;
        }
    }
    plan.regulatory[0]=board.reg_domain[0];plan.regulatory[1]=board.reg_domain[1];
    plan.radio=rom->radio.state;plan.board_valid=1;
    /* Cached sample is historical: never authorizes RX or TX. */
    *out=plan;return plan.count!=0;
}

/* AR9002 receive-control register meanings checked against OpenBSD
 * athnreg.h, athn.c and ar5008.c (licenses in third_party/openbsd).
 * Deliberately separate execution from the not-yet-verified PHY setup. */
enum {
    RX_CR=0x0008,RX_DP=0x000c,RX_CFG=0x0014,RX_IER=0x0024,
    RX_CONFIG=0x0034,RX_Q_TXE=0x0840,RX_STA=0x8004,
    RX_FILTER=0x803c,RX_DIAG=0x8048,RX_PHYERR=0x810c,RX_TIMER=0x8240,
    RX_ENABLE=4,RX_DISABLE=0x20,RX_NOACK=0x1e,RX_BLOCK=0x02000020,
    RX_UNSAFE_DIAG=0x007000c1
};
struct rx_exec {
    const struct ar9287_rx_io *io;
    struct ar9287_rx_trace *t;
    unsigned channel;
    int master;
};
static int rx_guard(struct rx_exec *x){
    return x->io->guard(x->io->ctx,x->channel,x->master)==1;
}
static int rx_read(struct rx_exec *x,unsigned reg,uint32_t *v){
    x->t->reg=reg;x->t->observed=UINT32_MAX;
    if(!rx_guard(x)||x->io->read(x->io->ctx,reg,v)!=1)return 0;
    x->t->observed=*v;return *v!=UINT32_MAX;
}
static int rx_expect(struct rx_exec *x,unsigned reg,uint32_t mask,uint32_t expected){
    uint32_t v;return rx_read(x,reg,&v)&&(v&mask)==expected;
}
static int rx_write(struct rx_exec *x,unsigned reg,uint32_t v){
    x->t->reg=reg;x->t->observed=UINT32_MAX;
    return rx_guard(x)&&x->io->write(x->io->ctx,reg,v)==1;
}
static int rx_set(struct rx_exec *x,unsigned reg,uint32_t mask,uint32_t v){
    uint32_t before;
    return rx_read(x,reg,&before)&&rx_write(x,reg,(before&~mask)|v)&&rx_expect(x,reg,mask,v);
}
static int rx_tx_idle(struct rx_exec *x){
    if(!rx_expect(x,RX_Q_TXE,0x3ff,0)||
       !rx_expect(x,RX_STA,0x30000,0)||!rx_expect(x,RX_TIMER,UINT32_MAX,0))return 0;
    for(unsigned i=0;i<10;i++)
        if(!rx_expect(x,0x800+4*i,UINT32_MAX,0)||!rx_expect(x,0xa00+4*i,3,0))return 0;
    return 1;
}
static int rx_wait(struct rx_exec *x){
    return rx_guard(x)&&x->io->wait(x->io->ctx)==1&&rx_guard(x);
}
static int rx_drain(const struct ar9287_rx_io *o){
    for(unsigned i=0;i<100;i++){
        if(o->drained(o->ctx)==1)return 1;
        if(o->wait(o->ctx)!=1)break;
    }
    return 0;
}
int ar9287_rx_run(const struct ar9287_rx_io *o,const struct ar9287_rx_burst *b,
                  const struct ar9287_rx_desc *d,const uint8_t *const *buf,
                  unsigned ch,unsigned dwell,struct ar9287_scan_result *out,
                  struct ar9287_rx_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_rx_trace){.phase=AR_RX_PREFLIGHT,.quarantine=1};
    if(!o||!o->guard||!o->read||!o->write||!o->set_master||!o->drained||
       !o->arena||!o->wait||!plan_valid(b)||!d||!buf||!out||
       ch<1||ch>13||!dwell||dwell>500)return 0;
    struct rx_exec x={o,t,ch,0};
    /* No register or DMA changes before exclusive mapping and ownership. */
    if(!rx_guard(&x)||o->drained(o->ctx)!=1||o->arena(o->ctx,b,d,buf)!=1)return 0;
    for(unsigned i=0;i<b->count;i++){
        if(!buf[i]||d[i].link!=(i+1<b->count?b->desc_phys+64*(i+1):0)||
           d[i].data!=b->buf_phys[i]||d[i].ctl0||d[i].ctl1!=AR9287_RX_BYTES)return 0;
        for(unsigned j=0;j<9;j++)if(d[i].status[j])return 0;
        for(unsigned j=0;j<3;j++)if(d[i].pad[j])return 0;
    }
    if(!rx_expect(&x,RX_CR,RX_ENABLE,0)||!rx_expect(&x,RX_CFG,0x1f,0)||
       !rx_expect(&x,RX_IER,1,0)||!rx_tx_idle(&x)||
       !rx_expect(&x,RX_DIAG,RX_UNSAFE_DIAG,0))return 0;
    t->phase=AR_RX_STAGE;
    if(!rx_set(&x,RX_DIAG,RX_NOACK|RX_BLOCK,RX_NOACK|RX_BLOCK)||
       !rx_set(&x,RX_CONFIG,0x1f,5)||
       !rx_set(&x,RX_PHYERR,UINT32_MAX,0)||
       !rx_set(&x,RX_FILTER,UINT32_MAX,0x14))goto fail;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    if(!rx_write(&x,RX_DP,b->desc_phys)||!rx_expect(&x,RX_DP,UINT32_MAX,b->desc_phys)||
       !rx_tx_idle(&x)||!rx_guard(&x))goto fail;
    t->phase=AR_RX_START;
    if(o->set_master(o->ctx,1)!=1)goto fail;
    x.master=1;
    if(!rx_guard(&x)||!rx_write(&x,RX_CR,RX_ENABLE)||
       !rx_expect(&x,RX_CR,RX_ENABLE,RX_ENABLE)||
       !rx_set(&x,RX_DIAG,RX_NOACK|RX_BLOCK,RX_NOACK))goto fail;
    t->phase=AR_RX_DWELL;
    for(unsigned i=0;i<dwell;i++){
        if(!rx_wait(&x)||!rx_tx_idle(&x)||
           !rx_expect(&x,RX_DIAG,RX_NOACK|RX_BLOCK|RX_UNSAFE_DIAG,RX_NOACK)||
           !rx_expect(&x,RX_IER,1,0))goto fail;
    }
    t->phase=AR_RX_STOP;
    if(!rx_set(&x,RX_DIAG,RX_NOACK|RX_BLOCK,RX_NOACK|RX_BLOCK)||
       !rx_write(&x,RX_CR,RX_DISABLE))goto fail;
    for(unsigned i=0;i<100;i++){
        uint32_t cr;
        if(!rx_read(&x,RX_CR,&cr))goto fail;
        if(!(cr&RX_ENABLE)){t->stopped=1;break;}
        if(!rx_wait(&x))goto fail;
    }
    if(!t->stopped)goto fail;
    t->phase=AR_RX_ISOLATE;
    if(o->set_master(o->ctx,0)!=1)goto fail;
    x.master=0;t->isolated=1;
    if(!rx_drain(o)||!rx_guard(&x)||o->arena(o->ctx,b,d,buf)!=1)goto fail;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    t->phase=AR_RX_COLLECT;
    struct ar9287_scan_result result={0};
    if(!ar9287_rx_collect(b,d,buf,ch,&result))goto fail;
    *out=result;t->phase=AR_RX_DONE;t->reg=0;t->observed=0;t->quarantine=0;
    return 1;
fail:
    /* Preserve primary diagnostics. Never write MMIO after guard loss.
     * Isolation alone does not prove the stopped engine or arena reusable. */
    t->isolated=o->set_master(o->ctx,0)==1;
    return 0;
}
