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
#include "wpa2.h"
#include "ar9287-ini-data.h"
#include <stddef.h>
_Static_assert(sizeof(struct ar9287_rx_desc)==64,"AR9002 descriptor size");
_Static_assert(AR9287_RX_MAX*64u<=4096u-64u,"keep descriptor tail guard");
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
            a.wpa2_psk_ccmp=(uint8_t)wpa2_rsn_profile(v,len);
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
        /* Keep the strongest valid observation, not an invalid sentinel
         * or a weaker later beacon. Security is still the latest hint. */
        if(ar9287_rssi_known(a->rssi)&&(!ar9287_rssi_known(old->rssi)||a->rssi>old->rssi))
            old->rssi=a->rssi;
        old->security=a->security;old->wpa2_psk_ccmp=a->wpa2_psk_ccmp;r->accepted++;return;
    }
    if(r->count==AR9287_AP_MAX){r->full++;return;}
    r->aps[r->count++]=*a;r->accepted++;
}
/* Validate all immutable descriptors before reading any payload. */
static int rx_prefix(const struct ar9287_rx_burst *b,const struct ar9287_rx_desc *d,
                     const uint8_t *const *buf,unsigned *completed){
    if(!plan_valid(b)||!d||!buf||!completed)return 0;
    unsigned done=0,hole=0;
    for(unsigned i=0;i<b->count;i++){
        if(!buf[i]||d[i].link!=(i+1<b->count?b->desc_phys+64*(i+1):0)||
           d[i].data!=b->buf_phys[i]||d[i].ctl0||d[i].ctl1!=AR9287_RX_BYTES)return 0;
        for(unsigned j=0;j<3;j++)if(d[i].pad[j])return 0;
        if(!(d[i].status[8]&1u))hole=1;
        else if(hole)return 0;
        else done++;
    }
    *completed=done;return 1;
}
int ar9287_rx_copy_protected(const struct ar9287_rx_burst *b,const struct ar9287_rx_desc *d,
                     const uint8_t *const *buf,const struct ar9287_rx_trace *t,unsigned index,
                     const uint8_t station[6],const uint8_t bssid[6],uint8_t *out,unsigned cap){
    unsigned done=0;
    if(!t||t->phase!=AR_RX_DONE||!t->isolated||!t->stopped||t->quarantine||
       !station||!bssid||!mac_valid(station)||!mac_valid(bssid)||equal(station,bssid,6)||
       !out||!rx_prefix(b,d,buf,&done))return -1;
    if(index>=done)return 0;
    uint32_t s=d[index].status[8],l=d[index].status[1];
    unsigned n=l&0xfffu;
    /* Require complete unfragmented software-encrypted FromDS data.
     * FCS is still on the DMA buffer. Reject split tails as well. */
    if((index&&(d[index-1].status[1]&0x1000u))||(l&0x1000u)||
       !(s&2u)||(s&0xc004007cu)||n<52||n>1552u||n>AR9287_RX_BYTES)return 0;
    const uint8_t *p=buf[index];n-=4;
    if(n>cap||p[0]!=8||(p[1]&~0x28u)!=0x42u||(p[22]&15u)||
       !equal(p+10,bssid,6)||(!equal(p+4,station,6)&&!(p[4]&1u))||
       !mac_valid(p+16)||fcs(p,n)!=le32(p+n))return 0;
    copy(out,p,n);return (int)n;
}
int ar9287_rx_copy_handshake(const struct ar9287_rx_burst *b,const struct ar9287_rx_desc *d,
    const uint8_t *const *buf,const struct ar9287_rx_trace *t,unsigned index,
    const uint8_t station[6],const uint8_t bssid[6],enum ar9287_handshake_rx kind,
    uint8_t *out,unsigned cap){
    unsigned done=0;
    if(!t||t->phase!=AR_RX_DONE||!t->isolated||!t->stopped||t->quarantine||
       !station||!bssid||!mac_valid(station)||!mac_valid(bssid)||equal(station,bssid,6)||
       !out||kind<AR_RX_BEACON||kind>AR_RX_EAPOL||!rx_prefix(b,d,buf,&done))return -1;
    if(index>=done)return 0;
    uint32_t s=d[index].status[8],l=d[index].status[1];
    unsigned n=l&0xfffu;
    if((index&&(d[index-1].status[1]&0x1000u))||(l&0x1000u)||
       !(s&2u)||(s&0xc004007cu)||n<28||n>cap||n>AR9287_RX_BYTES)return 0;
    const uint8_t *p=buf[index];
    if((p[22]&15u)||!equal(p+10,bssid,6)||!equal(p+16,bssid,6)||
       fcs(p,n-4)!=le32(p+n-4))return 0;
    if(kind==AR_RX_EAPOL){
        static const uint8_t llc[]={0xaa,0xaa,3,0,0,0,0x88,0x8e};
        if(n<135||n>WPA2_EAPOL_MAX+36||p[0]!=8||(p[1]&~8u)!=2||
           !equal(p+4,station,6)||!equal(p+24,llc,sizeof(llc))||
           p[33]!=3||((unsigned)p[34]*256u+p[35])!=n-40)return 0;
    }else{
        static const uint8_t types[]={0x80,0xb0,0x10};
        static const uint8_t broadcast[]={255,255,255,255,255,255};
        if(n>WPA2_JOIN_FRAME_MAX||p[0]!=types[kind]||(p[1]&~8u)||
           !equal(p+4,kind==AR_RX_BEACON?broadcast:station,6)||
           n<(kind==AR_RX_BEACON?42u:34u))return 0;
    }
    copy(out,p,n);return (int)n;
}
int ar9287_rx_auth_status(const struct ar9287_rx_burst *b,const struct ar9287_rx_desc *d,
    const uint8_t *const *buf,const struct ar9287_rx_trace *t,const uint8_t station[6],
    const uint8_t bssid[6],unsigned *status){
    if(!status||!plan_valid(b))return -1;
    unsigned found=0,result=0;
    uint8_t frame[34];
    for(unsigned i=0;i<b->count;i++){
        int n=ar9287_rx_copy_handshake(b,d,buf,t,i,station,bssid,AR_RX_AUTH,frame,sizeof(frame));
        if(n<0)return -1;
        if(n!=34||le16(frame+24)||le16(frame+26)!=2)continue;
        unsigned v=le16(frame+28);
        if(found&&v!=result)return -1;
        found=1;result=v;
    }
    if(found)*status=result;
    return (int)found;
}
int ar9287_rx_select_beacon(const struct ar9287_rx_burst *b,const struct ar9287_rx_desc *d,
    const uint8_t *const *buf,const struct ar9287_phy_trace *pt,const struct ar9287_rx_trace *rt,
    const struct ar9287_phy_result *cal,const struct wpa2_join_peer *peer,uint8_t *out,unsigned cap){
    if(!out||!cap||cap>WPA2_JOIN_FRAME_MAX)return -1;
    zero(out,cap);
    unsigned completed=0;
    if(!peer||!cal||!pt||!rt||!peer->ssid_len||peer->ssid_len>32||
       peer->channel<1||peer->channel>13||cal->channel.channel!=peer->channel||
       cal->channel.mhz!=2412u+5u*(peer->channel-1u)||!cal->agc_done||!cal->nf_done||
       cal->iq_done||!cal->iq_factory||pt->phase!=AR_PHY_DONE||!pt->phy_inactive||
       !pt->isolated||!pt->rf_released||!pt->rx_verified||pt->quarantine||
       rt->phase!=AR_RX_DONE||!rt->isolated||!rt->stopped||rt->quarantine||
       !rx_prefix(b,d,buf,&completed))return -1;
    for(unsigned i=0;i<completed;i++){
        int n=ar9287_rx_copy_handshake(b,d,buf,rt,i,peer->station,peer->ap,AR_RX_BEACON,out,cap);
        if(n>0&&wpa2_join_beacon_valid(peer,out,(unsigned)n))return n;
        zero(out,cap);
        if(n<0)return -1;
    }
    return 0;
}
int ar9287_rx_collect(const struct ar9287_rx_burst *b,const struct ar9287_rx_desc *d,
                     const uint8_t *const *buf,unsigned channel,struct ar9287_scan_result *r){
    unsigned done=0;
    if(!r||r->count>AR9287_AP_MAX||channel<1||channel>13||!rx_prefix(b,d,buf,&done))return 0;
    if(done==b->count)r->saturated++; /* finite chain filled; discovery may be incomplete */
    int split=0;
    for(unsigned i=0;i<done;i++){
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
        b.iq_factory[i]=(uint16_t)(((uint32_t)rb(r,m+28+i)&63u)<<5|(rb(r,m+30+i)&31u));
        setting(&b,0x9920+off,0x7ff,b.iq_factory[i],0);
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
/* AR9287 EEPROM packed layout, checked against Linux v6.12
 * eeprom.h/eeprom_9287.c. 198-byte header/piers, 2*3*40-byte
 * open-loop calibration entries, then 3*5-byte CCK targets,
 * 3*5-byte OFDM targets, two 3*9-byte HT target tables, 12 CTL
 * indices and 12*2*4*2-byte CTL edges. No multibyte endian
 * conversion for any of these byte arrays. Do not copy another
 * chipset's eight-edge count into AR9287's four-edge rows.
 * Independent conservative interpolation and CTL intersection. */
enum { CCK_TARGET=438, OFDM_TARGET=453, HT20_TARGET=468, OFDM_CTL_INDEX=522, OFDM_CTL_DATA=534 };
_Static_assert(OFDM_CTL_DATA+12*2*4*2==AR9287_ROM_WORDS*2,"AR9287 CTL extent");
static unsigned lower(unsigned a,unsigned b){return a<b?a:b;}
static int rate_target(const struct ar9287_rom *r,unsigned base,unsigned rates,
    unsigned bin,unsigned rate,unsigned *out){
    if(rate>=rates)return 0;
    unsigned prev=0,pp=0,found=0,value=0,ended=0;
    for(unsigned i=0;i<3;i++){
        unsigned at=base+(rates+1)*i,f=rb(r,at),p=rb(r,at+1+rate);
        if(f==255){ended=1;continue;}
        if(ended||f<112||f>184||f<=prev||!p||p>63)return 0;
        /* Validate the entire selected target row, including unused rates. */
        for(unsigned j=1;j<=rates;j++)if(!rb(r,at+j)||rb(r,at+j)>63)return 0;
        if(bin==f){value=p;found=1;}
        else if(prev&&bin>prev&&bin<f){
            /* Weighted interpolation floors toward a lower power. */
            value=(pp*(f-bin)+p*(bin-prev))/(f-prev);found=1;
        }
        prev=f;pp=p;
    }
    if(!found)return 0;
    *out=value;return 1;
}
static int ofdm_target(const struct ar9287_rom *r,unsigned bin,unsigned rate,unsigned *out){
    return rate_target(r,OFDM_TARGET,4,bin,rate,out);
}
static int ofdm_edge(const struct ar9287_rom *r,unsigned at,unsigned bin,unsigned *out){
    unsigned prev=0,prev_ctl=0,found=0,value=0,ended=0;
    for(unsigned i=0;i<4;i++){
        unsigned f=rb(r,at+2*i),ctl=rb(r,at+2*i+1);
        if(f==255){ended=1;continue;}
        if(ended||f<112||f>184||f<=prev||!(ctl&63u))return 0;
        if(bin==f){value=ctl&63u;found=1;}
        else if(prev&&bin>prev&&bin<f&&(prev_ctl&0xc0u)){
            value=prev_ctl&63u;found=1;
        }
        prev=f;prev_ctl=ctl;
    }
    if(!prev)return 0; /* malformed or empty row */
    if(!found)return 2; /* valid row, no explicit bound at this frequency */
    *out=value;return 1;
}
/* Exact group: all duplicate rows must explicitly cover the channel.
 * World SD_NO_CTL (ath9k v6.12 regd.c/regd_common.h, eeprom_9287.c):
 * intersect every mode-matching regulatory group, not a guessed ETSI row.
 * Unlike ath9k's MAX_RATE_POWER fallback, require at least one explicit
 * edge for each mode. Invalid rows still fail; a valid non-covering row
 * supplies no restriction, as in ath9k_hw_get_max_edge_power. */
static int rate_edge(const struct ar9287_rom *r,unsigned bin,unsigned ctl,unsigned *out){
    unsigned edge=63,matched=0,ended=0;
    for(unsigned i=0;i<12;i++){
        unsigned index=rb(r,OFDM_CTL_INDEX+i);
        if(!index){ended=1;continue;}
        if(ended)return 0;
        unsigned world=(ctl&0xf0u)==0xe0u;
        if(world?(index&15u)!=(ctl&15u):index!=ctl)continue;
        unsigned v;
        int coverage=ofdm_edge(r,OFDM_CTL_DATA+16*i,bin,&v);
        if(!coverage||(!world&&coverage!=1))return 0;
        if(coverage==1){edge=lower(edge,v);matched=1;}
    }
    if(!matched)return 0;
    *out=edge;return 1;
}
int ar9287_ofdm_ceiling(const struct ar9287_rom *r,unsigned ch,
    unsigned chain,unsigned group,unsigned eirp,struct ar9287_ofdm_ceiling *out){
    struct ar9287_board b;
    if(!out||!r||r->revision!=2||ch<1||ch>13||
       (chain!=1&&chain!=2)||!group||(group&~0xf0u)||group>0xe0||
       (group==0xe0&&(ch>11||!(ar9287_passive_mask(r)&(1u<<(ch-1)))))||
       !eirp||eirp>63||!ar9287_board_decode(r,&b)||!(b.tx_mask&chain))return 0;
    unsigned mhz=2407+5*ch,bin=mhz-2300,target,edge;
    if(!ofdm_target(r,bin,0,&target)||!rate_edge(r,bin,group|2u,&edge))return 0;
    /* Positive antenna gain consumes EIRP headroom; never raise the
     * conducted ceiling for negative gain. Gain bytes are signed dB. */
    int gain=(int8_t)rb(r,108+(chain==2));
    if(gain>0&&(unsigned)(2*gain)>=eirp)return 0;
    unsigned conducted=eirp-(gain>0?(unsigned)(2*gain):0u);
    unsigned ceiling=lower(lower(target,edge),conducted);
    if(!ceiling)return 0;
    *out=(struct ar9287_ofdm_ceiling){mhz,chain,group|2u,target,edge,conducted,ceiling};
    return 1;
}
/* Legacy OFDM fields only, AR9287 20MHz open-loop table.
 * Linux v6.12 ath9k/eeprom_9287.c maps target groups 0/0/0/0 and
 * 0/1/2/3 to RATE1/RATE2. The -5 dB table offset adds 10 half-dB
 * units. Reject an unrepresentable value instead of wrapping six bits.
 * No authorization, no CCK/HT/ACK/CTS or descriptor power implied. */
int ar9287_ofdm_table(const struct ar9287_rom *r,unsigned ch,
    unsigned chain,unsigned group,unsigned eirp,struct ar9287_ofdm_table *out){
    struct ar9287_ofdm_ceiling c;
    struct ar9287_olpc_reference ref;
    struct ar9287_ofdm_table t={0};
    if(!out||!ar9287_ofdm_ceiling(r,ch,chain,group,eirp,&c)||
       !ar9287_olpc_reference(r,ch,chain,&ref))return 0;
    t.mhz=c.mhz;t.chain=chain;t.ctl_index=c.ctl_index;
    for(unsigned i=0;i<4;i++){
        unsigned p;
        if(!ofdm_target(r,c.mhz-2300,i,&p))return 0;
        p=lower(p,lower(c.edge_half_dbm,c.conducted_limit_half_dbm));
        if(!p||p>53)return 0;
        t.ceiling[i]=p;
        t.rate2|=(p+10u)<<(8*i);
    }
    t.rate1=(t.ceiling[0]+10u)*0x01010101u;
    *out=t;return 1;
}
/* Complete 2.4GHz 20MHz, single-chain rate table, not a TX grant.
 * CCK CTL mode 1 and HT20 mode 5 must both be independently bounded.
 * Legacy XR uses the OFDM group-0 value; HT40 remains unsupported. */
int ar9287_ht20_power_table(const struct ar9287_rom *r,unsigned ch,
    unsigned chain,unsigned group,unsigned eirp,struct ar9287_ht20_power_table *out){
    struct ar9287_ofdm_table ofdm;
    struct ar9287_ofdm_ceiling c;
    struct ar9287_ht20_power_table t={0};
    if(!out||!ar9287_ofdm_table(r,ch,chain,group,eirp,&ofdm)||
       !ar9287_ofdm_ceiling(r,ch,chain,group,eirp,&c))return 0;
    t.mhz=c.mhz;t.chain=chain;t.ctl_group=group;
    t.words[0]=ofdm.rate1;t.words[1]=ofdm.rate2;
    unsigned bin=c.mhz-2300,edge,cck[4],ht[8];
    if(!rate_edge(r,bin,group|1u,&edge))return 0;
    for(unsigned i=0;i<4;i++){
        unsigned p;
        if(!rate_target(r,CCK_TARGET,4,bin,i,&p))return 0;
        p=lower(p,lower(edge,c.conducted_limit_half_dbm));
        if(!p||p>53)return 0;
        cck[i]=p+10u;
    }
    t.words[2]=cck[0]|((ofdm.ceiling[0]+10u)<<8)|cck[1]<<16|cck[1]<<24;
    t.words[3]=cck[2]|cck[2]<<8|cck[3]<<16|cck[3]<<24;
    if(!rate_edge(r,bin,group|5u,&edge))return 0;
    for(unsigned i=0;i<8;i++){
        unsigned p;
        if(!rate_target(r,HT20_TARGET,8,bin,i,&p))return 0;
        p=lower(p,lower(edge,c.conducted_limit_half_dbm));
        if(!p||p>53)return 0;
        ht[i]=p+10u;
        t.words[4+i/4]|=ht[i]<<(8*(i%4));
    }
    *out=t;return 1;
}
int ar9287_olpc_reference(const struct ar9287_rom *r,unsigned ch,
    unsigned chain,struct ar9287_olpc_reference *out){
    struct ar9287_board b;
    if(!r||!out||r->revision!=2||ch<1||ch>13||(chain!=1&&chain!=2)||
       !ar9287_board_decode(r,&b)||b.open_loop!=1||!(b.tx_mask&chain))return 0;
    /* AR9287 v6.12 eeprom_9287.c and OpenBSD ar9287.c take the
     * arithmetic mean of the two enclosing signed factory references.
     * No out-of-range calibration extrapolation in this narrow path. */
    unsigned base=198+(chain==2?120:0),bin=107+5*ch,prev=0,found=0;
    int ref=0,previous=0;
    for(unsigned i=0;i<3&&b.pier[i]!=255;i++){
        unsigned f=b.pier[i];
        int p=(int8_t)rb(r,base+40*i);
        /* Refuse erased/unusable or out-of-range calibration entries. */
        unsigned pd=rb(r,base+40*i+10);
        if(p<0||p>63||!pd||pd==255)return 0;
        if(bin==f){ref=p;found=1;}
        else if(prev&&prev<bin&&bin<f){ref=(previous+p)/2;found=1;}
        previous=p;prev=f;
    }
    unsigned pdadc=rb(r,208),mask=rb(r,122);
    int offset=(int8_t)rb(r,32),temp=(int8_t)rb(r,33),pal=(int8_t)rb(r,34);
    /* This snapshot only supports the standard AR9287 -5 dB table
     * offset and a non-erased detector reference. No guess at PDADC. */
    if(!found||!pdadc||pdadc==255||!mask||(mask&~15u)||offset!=-5)return 0;
    *out=(struct ar9287_olpc_reference){2300+bin,chain,pdadc,mask,ref,offset,temp,pal};
    return 1;
}
#define LEN(a) (sizeof(a)/sizeof((a)[0]))
_Static_assert(LEN(ar9287_1_1_regs)==LEN(ar9287_1_1_vals_2g20),"mode tables");
_Static_assert(LEN(ar9287_1_1_cm_regs)==LEN(ar9287_1_1_cm_vals),"common tables");
_Static_assert(LEN(ar9287_1_1_rx_gain_regs)==LEN(ar9287_1_1_rx_gain_vals_2g),"gain tables");
_Static_assert(LEN(ar9287_1_1_tx_gain_regs)==LEN(ar9287_1_1_tx_gain_vals_2g),"TX gain tables");
/* OpenBSD ar5008_hw_init: modal, RX gain, TX gain, common.
 * The inactive executor below applies explicit safety overrides. */
unsigned ar9287_ini_count(void){return LEN(ar9287_1_1_regs)+LEN(ar9287_1_1_rx_gain_regs)+LEN(ar9287_1_1_tx_gain_regs)+LEN(ar9287_1_1_cm_regs);}
int ar9287_ini_setting(unsigned i,struct ar9287_reg_setting *out){
    if(!out)return 0;
    uint16_t reg;uint32_t value;
    if(i<LEN(ar9287_1_1_regs)){reg=ar9287_1_1_regs[i];value=ar9287_1_1_vals_2g20[i];}
    else if((i-=LEN(ar9287_1_1_regs))<LEN(ar9287_1_1_rx_gain_regs)){reg=ar9287_1_1_rx_gain_regs[i];value=ar9287_1_1_rx_gain_vals_2g[i];}
    else if((i-=LEN(ar9287_1_1_rx_gain_regs))<LEN(ar9287_1_1_tx_gain_regs)){reg=ar9287_1_1_tx_gain_regs[i];value=ar9287_1_1_tx_gain_vals_2g[i];}
    else if((i-=LEN(ar9287_1_1_tx_gain_regs))<LEN(ar9287_1_1_cm_regs)){reg=ar9287_1_1_cm_regs[i];value=ar9287_1_1_cm_vals[i];}
    else return 0;
    *out=(struct ar9287_reg_setting){reg,(reg>=0x7800&&reg<=0x78b4)?100:0,UINT32_MAX,value};return 1;
}

/* Inactive staging, not a complete ar5008_hw_init implementation.
 * Keep PCU blocked throughout (including the common DIAG word), suppress
 * autonomous TX, interrupt sources and calibration triggers. The upstream
 * tables include reserved/volatile registers; do not demand blanket equality.
 * Physical success remains unverified. Preserve platform GPIO routing. */
struct ini_exec {const struct ar9287_ini_io *o;struct ar9287_ini_trace *t;};
static int ini_safe(struct ini_exec *x){return x->o->safe(x->o->ctx)==1;}
static int ini_read(struct ini_exec *x,unsigned r,uint32_t *v){
    x->t->reg=r;x->t->observed=UINT32_MAX;
    if(!ini_safe(x)||x->o->read(x->o->ctx,r,v)!=1)return 0;
    x->t->observed=*v;return *v!=UINT32_MAX;
}
static int ini_check(struct ini_exec *x,unsigned r,uint32_t mask,uint32_t expected){
    uint32_t v;return ini_read(x,r,&v)&&(v&mask)==expected;
}
static int ini_flush(struct ini_exec *x){
    return ini_safe(x)&&x->o->flush(x->o->ctx)==1&&ini_safe(x);
}
static int ini_delay(struct ini_exec *x,unsigned us){
    return ini_flush(x)&&x->o->delay_us(x->o->ctx,us)==1&&ini_safe(x);
}
static int ini_write(struct ini_exec *x,unsigned r,uint32_t v){
    x->t->reg=r;x->t->observed=UINT32_MAX;
    if(!ini_safe(x)||x->o->write(x->o->ctx,r,v)!=1)return 0;
    x->t->writes++;return 1;
}
static int ini_set(struct ini_exec *x,unsigned r,uint32_t mask,uint32_t value,unsigned us){
    uint32_t v=value;
    if(mask!=UINT32_MAX){
        if(!ini_read(x,r,&v))return 0;
        v=(v&~mask)|value;
    }
    return ini_write(x,r,v)&&(us?ini_delay(x,us):ini_flush(x))&&
        ini_check(x,r,mask,value);
}
#define INI_DIAG_BLOCK 0x0200003eu
#define INI_DIAG_UNSAFE 0x007000c1u
static int ini_idle(struct ini_exec *x,int blocked){
    if(!ini_check(x,0x4020,UINT32_MAX,0x001812ff)||
       !ini_check(x,0x7044,15,2)||!ini_check(x,0x7014,0xffff,0x142c)||
       !ini_check(x,0x981c,1,0)||!ini_check(x,0x0008,4,0)||
       !ini_check(x,0x0024,1,0)||!ini_check(x,0x0840,0x3ff,0)||
       !ini_check(x,0x0014,0x1f,0))return 0;
    for(unsigned i=0;i<10;i++)
        if(!ini_check(x,0xa00+4*i,3,0))return 0;
    if(!blocked)return 1;
    if(!ini_check(x,0x8048,INI_DIAG_BLOCK|INI_DIAG_UNSAFE,INI_DIAG_BLOCK)||
       !ini_check(x,0x8240,UINT32_MAX,0)||!ini_check(x,0x832c,7,0)||
       !ini_check(x,0x8004,0x30000,0)||!ini_check(x,0x000c,UINT32_MAX,0))return 0;
    for(unsigned i=0;i<10;i++)
        if(!ini_check(x,0x800+4*i,UINT32_MAX,0))return 0;
    const unsigned irq[]={0x402c,0x4030,0x4034,0x403c};
    for(unsigned i=0;i<LEN(irq);i++)if(!ini_check(x,irq[i],UINT32_MAX,0))return 0;
    return 1;
}
static uint32_t ini_override(unsigned r,uint32_t v){
    switch(r){
    case 0x4030:case 0x403c:case 0x8240:case 0x832c:return 0;
    case 0x8048:return (v&~INI_DIAG_UNSAFE)|INI_DIAG_BLOCK;
    case 0x9860:return v&~0x10003u; /* no CAL/NF/filter-cal trigger */
    default:return v;
    }
}
/* These are platform GPIO output muxes, not board RF-calibration
 * values. Preserve firmware-selected routing and never drive RF kill. */
static int ini_skip(unsigned r){return r==0x4060||r==0x4064;}
int ar9287_ini_write_allowed(const struct ar9287_board *b,unsigned r){
    if(!b||!b->valid||b->count>AR9287_BOARD_SETTINGS||(r&3)||r>=0xe000||ini_skip(r))return 0;
    switch(r){
    case 0x8048:case 0x8240:case 0x832c:
    case 0x402c:case 0x4030:case 0x4034:case 0x403c:
    case 0x9800:case 0x9830:case 0x8344:case 0xa200:
    case 0x9804:case 0x8318:case 0x99a4:case 0xa39c:return 1;
    default:break;
    }
    for(unsigned i=0;i<ar9287_ini_count();i++){
        struct ar9287_reg_setting s;
        if(ar9287_ini_setting(i,&s)&&s.reg==r)return 1;
    }
    for(unsigned i=0;i<b->count;i++)if(b->settings[i].reg==r)return 1;
    return 0;
}
int ar9287_ini_prepare(const struct ar9287_rom *rom,const struct ar9287_ini_io *o,
                       struct ar9287_ini_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_ini_trace){.phase=AR_INI_PREFLIGHT,.quarantine=1};
    struct ar9287_board b;
    if(!o||!o->safe||!o->read||!o->write||!o->flush||!o->delay_us||
       !o->isolate||!rom||rom->revision!=2||!ar9287_board_decode(rom,&b))return 0;
    struct ini_exec x={o,t};
    if(!ini_idle(&x,0))goto fail;
    t->phase=AR_INI_BLOCK;
    if(!ini_set(&x,0x8048,INI_DIAG_BLOCK|INI_DIAG_UNSAFE,INI_DIAG_BLOCK,0)||
       !ini_set(&x,0x8240,UINT32_MAX,0,0)||!ini_set(&x,0x832c,7,0,0)||
       !ini_set(&x,0x402c,UINT32_MAX,0,0)||!ini_set(&x,0x4030,UINT32_MAX,0,0)||
       !ini_set(&x,0x4034,UINT32_MAX,0,0)||!ini_set(&x,0x403c,UINT32_MAX,0,0)||
       !ini_write(&x,0x9800,7)||!ini_write(&x,0x9830,1)||
       !ini_write(&x,0x9830,0)||!ini_flush(&x))goto fail;
    t->phase=AR_INI_TABLE;
    for(unsigned i=0;i<ar9287_ini_count();i++){
        t->index=i;
        struct ar9287_reg_setting s;
        if(!ar9287_ini_setting(i,&s))goto fail;
        if(ini_skip(s.reg)){t->skipped++;continue;}
        uint32_t v=ini_override(s.reg,s.value);
        if(v!=s.value)t->overrides++;
        if(!ini_write(&x,s.reg,v))goto fail;
        if(s.delay_us){if(!ini_delay(&x,s.delay_us))goto fail;}
        else if((i&31u)==0&&!ini_delay(&x,1))goto fail;
    }
    if(!ini_flush(&x)||!ini_idle(&x,1))goto fail;
    t->phase=AR_INI_HT20;t->index=0;
    /* ar5008_hw_init workarounds and HT20/chain setup, no TX power.
     * PHY mode 4 is the single-chip 2GHz dynamic mode. */
    if(!ini_set(&x,0x8344,0x02100000,0,0)||
       !ini_set(&x,0xa200,0x18f,4,0)||
       !ini_set(&x,0x9804,0x3ff,0x3c0,0)||
       !ini_set(&x,0x8318,UINT32_MAX,0,0)||
       !ini_set(&x,0x99a4,7,b.rx_mask,0)||
       !ini_set(&x,0xa39c,7,b.rx_mask,0))goto fail;
    t->phase=AR_INI_BOARD;
    for(unsigned i=0;i<b.count;i++){
        t->index=i;
        const struct ar9287_reg_setting *s=&b.settings[i];
        if(!ini_set(&x,s->reg,s->mask,s->value,s->delay_us))goto fail;
    }
    t->phase=AR_INI_VERIFY;t->index=0;
    if(!ini_idle(&x,1)||!ini_check(&x,0x997c,1,0)||
       !ini_check(&x,0x9c20,1,0)||!ini_check(&x,0x9860,0x10003,0)||
       !ini_check(&x,0x9920,0x10000,0)||!ini_check(&x,0xa200,0x18f,4)||
       !ini_check(&x,0x9804,0x3ff,0x3c0)||!ini_check(&x,0x8318,1,0)||
       !ini_check(&x,0x99a4,7,b.rx_mask)||!ini_check(&x,0xa39c,7,b.rx_mask)||
       o->isolate(o->ctx)!=1||!ini_safe(&x))goto fail;
    t->phase=AR_INI_DONE;t->reg=0;t->observed=0;t->isolated=1;t->quarantine=0;return 1;
fail:
    t->isolated=o->isolate(o->ctx)==1;return 0;
}

/* AR9287-specific field layout verified against Linux v6.12 ath9k
 * eeprom_9287.c, ar9002_phy.h and ar9002_calib.c. Independent, inactive
 * implementation: no rate table, transmit authorization or DMA start. */
int ar9287_olpc_stage(const struct ar9287_rom *r,unsigned ch,
                      const struct ar9287_ini_io *o,struct ar9287_ini_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_ini_trace){.phase=AR_INI_PREFLIGHT,.quarantine=1};
    struct ar9287_board b;
    struct ar9287_olpc_reference ref[2];
    if(!o||!o->safe||!o->read||!o->write||!o->flush||!o->isolate||
       !r||!ar9287_board_decode(r,&b))return 0;
    unsigned mask=0;
    for(unsigned i=0;i<2;i++)if(b.tx_mask&(1u<<i)){
        if(!ar9287_olpc_reference(r,ch,1u<<i,&ref[i]))return 0;
        mask=ref[i].xpd_mask;
    }
    if(!mask)return 0;
    unsigned n=0,gains=0;
    for(int i=3;i>=0;i--)if(mask&(1u<<i)){
        if(n<3)gains|=(unsigned)i<<(16+2*n);
        n++;
    }
    struct ini_exec x={o,t};
    if(!ini_idle(&x,1)||!ini_check(&x,0x9860,0x10003,0))goto fail;
    t->phase=AR_INI_BOARD;
    if(!ini_set(&x,0xa258,0x003fc000,gains|((n-1u)<<14),0))goto fail;
    for(unsigned i=0;i<2;i++){
        if(!ini_set(&x,0xa270+0x1000*i,0x03000000,0x03000000,0))goto fail;
        if((b.tx_mask&(1u<<i))&&
           !ini_set(&x,0xa398+0x1000*i,0x00ff0000,
                    (unsigned)ref[i].reference_half_dbm<<16,0))goto fail;
    }
    t->phase=AR_INI_VERIFY;
    if(!ini_idle(&x,1)||!ini_check(&x,0x9860,0x10003,0)||
       o->isolate(o->ctx)!=1||!ini_safe(&x))goto fail;
    t->phase=AR_INI_DONE;t->reg=0;t->observed=0;t->isolated=1;t->quarantine=0;return 1;
fail:
    t->isolated=o->isolate(o->ctx)==1;return 0;
}
int ar9287_ofdm_stage(const struct ar9287_rom *r,unsigned ch,unsigned chain,
    unsigned group,unsigned eirp,const struct ar9287_ini_io *o,struct ar9287_ini_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_ini_trace){.phase=AR_INI_PREFLIGHT,.quarantine=1};
    struct ar9287_ofdm_table table;
    struct ar9287_olpc_reference ref;
    if(!o||!o->safe||!o->read||!o->write||!o->flush||!o->isolate||
       !ar9287_ofdm_table(r,ch,chain,group,eirp,&table)||
       !ar9287_olpc_reference(r,ch,chain,&ref))return 0;
    struct ini_exec x={o,t};
    unsigned shift=chain==2?0x1000:0;
    if(!ini_idle(&x,1)||!ini_check(&x,0x9860,0x10003,0)||
       !ini_check(&x,0xa270+shift,0x03000000,0x03000000)||
       !ini_check(&x,0xa398+shift,0x00ff0000,(unsigned)ref.reference_half_dbm<<16))goto fail;
    t->phase=AR_INI_BOARD;
    if(!ini_set(&x,0x9934,0x3f3f3f3f,table.rate1,0)||
       !ini_set(&x,0x9938,0x3f3f3f3f,table.rate2,0))goto fail;
    t->phase=AR_INI_VERIFY;
    if(!ini_idle(&x,1)||!ini_check(&x,0x9860,0x10003,0)||
       o->isolate(o->ctx)!=1||!ini_safe(&x))goto fail;
    t->phase=AR_INI_DONE;t->reg=0;t->observed=0;t->isolated=1;t->quarantine=0;return 1;
fail:
    t->isolated=o->isolate(o->ctx)==1;return 0;
}
int ar9287_ht20_power_stage(const struct ar9287_rom *r,unsigned ch,unsigned chain,
    unsigned group,unsigned eirp,const struct ar9287_ini_io *o,struct ar9287_ini_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_ini_trace){.phase=AR_INI_PREFLIGHT,.quarantine=1};
    struct ar9287_ht20_power_table table;
    struct ar9287_olpc_reference ref;
    if(!o||!o->safe||!o->read||!o->write||!o->flush||!o->isolate||
       !ar9287_ht20_power_table(r,ch,chain,group,eirp,&table)||
       !ar9287_olpc_reference(r,ch,chain,&ref))return 0;
    struct ini_exec x={o,t};
    unsigned shift=chain==2?0x1000:0;
    static const unsigned regs[6]={0x9934,0x9938,0xa234,0xa238,0xa38c,0xa390};
    if(!ini_idle(&x,1)||!ini_check(&x,0x9860,0x10003,0)||
       !ini_check(&x,0xa270+shift,0x03000000,0x03000000)||
       !ini_check(&x,0xa398+shift,0x00ff0000,(unsigned)ref.reference_half_dbm<<16))goto fail;
    t->phase=AR_INI_BOARD;
    for(unsigned i=0;i<6;i++){
        t->index=i;
        if(!ini_set(&x,regs[i],0x3f3f3f3f,table.words[i],0))goto fail;
    }
    t->phase=AR_INI_VERIFY;t->index=0;
    for(unsigned i=0;i<6;i++)if(!ini_check(&x,regs[i],0x3f3f3f3f,table.words[i]))goto fail;
    if(!ini_idle(&x,1)||!ini_check(&x,0x9860,0x10003,0)||
       o->isolate(o->ctx)!=1||!ini_safe(&x))goto fail;
    t->phase=AR_INI_DONE;t->reg=0;t->observed=0;t->isolated=1;t->quarantine=0;return 1;
fail:
    t->isolated=o->isolate(o->ctx)==1;return 0;
}
/* ath9k v6.12 hw.c/hw.h: AR9287 pre-1.3 mixed 2GHz clock is
 * 44MHz, SIFS=(10-2)*44, conservative long slot=20*44, early timeout
 * workaround ACK=64us and CTS=48us. Preserve exact baseline EEPROM/INI
 * independent latency and EIFS. No short-slot negotiation or 117MHz
 * async FIFO mode is allowed in this revision-specific path. */
int ar9287_mac_timing_stage(const struct ar9287_rom *r,const struct ar9287_ini_io *o,
                            struct ar9287_ini_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_ini_trace){.phase=AR_INI_PREFLIGHT,.quarantine=1};
    struct ar9287_board b;
    if(!o||!o->safe||!o->read||!o->write||!o->flush||!o->isolate||
       !r||r->revision!=2||!ar9287_board_decode(r,&b))return 0;
    struct ini_exec x={o,t};
    if(!ini_idle(&x,1)||!ini_check(&x,0x9860,0x10003,0)||
       !ini_check(&x,0xa200,0x18f,4)||!ini_check(&x,0x10f0,0x10000008,0)||
       !ini_check(&x,0x801c,0x1fffc07f,0x12e0002b)||
       !ini_check(&x,0x10b0,0xffff,0x3e38))goto fail;
    t->phase=AR_INI_BOARD;
    if(!ini_set(&x,0x1030,0xffff,352,0)||!ini_set(&x,0x1070,0xffff,880,0)||
       !ini_set(&x,0x8014,0x3fff3fff,(2112u<<16)|2816u,0))goto fail;
    t->phase=AR_INI_VERIFY;
    if(!ini_idle(&x,1)||!ini_check(&x,0x1030,0xffff,352)||
       !ini_check(&x,0x1070,0xffff,880)||!ini_check(&x,0x8014,0x3fff3fff,0x08400b00)||
       !ini_check(&x,0x801c,0x1fffc07f,0x12e0002b)||
       !ini_check(&x,0x10b0,0xffff,0x3e38)||
       o->isolate(o->ctx)!=1||!ini_safe(&x))goto fail;
    t->phase=AR_INI_DONE;t->reg=0;t->observed=0;t->isolated=1;t->quarantine=0;return 1;
fail:
    t->isolated=o->isolate(o->ctx)==1;return 0;
}
/* Register facts: Linux v6.12 ath/reg.h, ath9k/reg.h and
 * ath9k_hw_write_associd. Independent isolated programming; do not
 * enable automatic response, decrypt or transmit in this stage. */
/* All-ones is the legitimate exact BSSID-mask low word. Require a
 * readable intermediate word and recheck the independent SREV witness;
 * do not relax the generic all-ones MMIO failure check. */
static int station_mask_check(struct ini_exec *x){
    uint32_t v;
    if(!ini_check(x,0x4020,UINT32_MAX,0x001812ff))return 0;
    x->t->reg=0x80e0;x->t->observed=UINT32_MAX;
    if(!ini_safe(x)||x->o->read(x->o->ctx,0x80e0,&v)!=1)return 0;
    x->t->observed=v;
    return v==UINT32_MAX&&ini_check(x,0x4020,UINT32_MAX,0x001812ff);
}
int ar9287_station_stage(const struct ar9287_rom *r,const uint8_t bssid[6],unsigned aid,
    const struct ar9287_ini_io *o,struct ar9287_ini_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_ini_trace){.phase=AR_INI_PREFLIGHT,.quarantine=1};
    struct ar9287_board b;
    if(!o||!o->safe||!o->read||!o->write||!o->flush||!o->isolate||
       !r||r->revision!=2||!ar9287_board_decode(r,&b)||!bssid||
       !mac_valid(r->mac)||!mac_valid(bssid)||equal(r->mac,bssid,6)||aid>2007)return 0;
    struct ini_exec x={o,t};
    if(!ini_idle(&x,1)||!ini_check(&x,0x9860,0x10003,0)||
       !ini_check(&x,0x803c,UINT32_MAX,0))goto fail;
    /* Clear AP/IBSS/power-save/PCF; disable key search while software
     * handles CCMP. Preserve unrelated station mode bits. */
    static const unsigned regs[]={0x8000,0x8004,0x8008,0x800c,0x80e0,0x80e4};
    static const uint32_t masks[]={UINT32_MAX,0x001fffff,UINT32_MAX,0x07ffffff,UINT32_MAX,0xffff};
    uint32_t values[]={le32(r->mac),le16(r->mac+4)|0x80000u,le32(bssid),
        le16(bssid+4)|(aid<<16),UINT32_MAX,0xffff};
    t->phase=AR_INI_BOARD;
    for(unsigned i=0;i<6;i++){
        t->index=i;
        if(i==4){
            if(!ini_set(&x,regs[i],UINT32_MAX,0xfffffffe,0)||
               !ini_write(&x,regs[i],UINT32_MAX)||!ini_flush(&x)||!station_mask_check(&x))goto fail;
        }else if(!ini_set(&x,regs[i],masks[i],values[i],0))goto fail;
    }
    t->phase=AR_INI_VERIFY;
    for(unsigned i=0;i<6;i++){
        if(i==4){if(!station_mask_check(&x))goto fail;}
        else if(!ini_check(&x,regs[i],masks[i],values[i]))goto fail;
    }
    if(!ini_idle(&x,1)||!ini_check(&x,0x803c,UINT32_MAX,0)||
       !ini_check(&x,0x9860,0x10003,0)||o->isolate(o->ctx)!=1||!ini_safe(&x))goto fail;
    t->phase=AR_INI_DONE;t->reg=0;t->observed=0;t->isolated=1;t->quarantine=0;return 1;
fail:
    t->isolated=o->isolate(o->ctx)==1;return 0;
}
int ar9287_join_write_allowed(const struct wpa2_join_peer *p,unsigned reg,uint32_t before,uint32_t after){
    if(!p||!mac_valid(p->station)||!mac_valid(p->ap)||equal(p->station,p->ap,6))return 0;
    uint32_t mask=UINT32_MAX,value;
    switch(reg){
    case 0x1030:mask=0xffff;value=352;break;
    case 0x1070:mask=0xffff;value=880;break;
    case 0x8014:mask=0x3fff3fff;value=0x08400b00;break;
    case 0x8000:value=le32(p->station);break;
    case 0x8004:mask=0x001fffff;value=le16(p->station+4)|0x80000u;break;
    case 0x8008:value=le32(p->ap);break;
    case 0x800c:mask=0x07ffffff;value=le16(p->ap+4);break;
    case 0x80e0:return after==0xfffffffeu||(before==0xfffffffeu&&after==UINT32_MAX);
    case 0x80e4:mask=0xffff;value=0xffff;break;
    default:return 0;
    }
    return before!=UINT32_MAX&&(after&mask)==value&&((before^after)&~mask)==0;
}
int ar9287_join_stage(const struct ar9287_rom *r,const struct wpa2_join_peer *p,
    const uint8_t *frame,unsigned n,const struct ar9287_ini_io *o,struct ar9287_join_stage_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_join_stage_trace){.phase=AR_JOIN_PREFLIGHT,
        .detail={.phase=AR_INI_PREFLIGHT,.quarantine=1}};
    if(!r||!p||!frame||n<42||n>WPA2_JOIN_FRAME_MAX||!equal(r->mac,p->station,6)||
       fcs(frame,n-4)!=le32(frame+n-4)||!wpa2_join_beacon_valid(p,frame,n))return 0;
    t->phase=AR_JOIN_TIMING;
    if(!ar9287_mac_timing_stage(r,o,&t->detail))return 0;
    t->phase=AR_JOIN_STATION;
    if(!ar9287_station_stage(r,p->ap,0,o,&t->detail))return 0;
    t->phase=AR_JOIN_STAGED;return 1;
}
/* Independent first-frame policy, using factory OLPC exactly as the
 * ath9k AR9287 EEPROM power setup does before periodic temperature
 * compensation. Sources: Linux v6.12 eeprom_9287.c, ar9002_calib.c,
 * ar9002_phy.h; regd.c world 1..11 and UK IR2030/7/1.
 * No power estimate from noise/IQ, no fabricated detector sample. */
enum ar9287_first_tx_gate ar9287_first_tx_check(const struct ar9287_rom *r,unsigned ch,unsigned gb,
    struct ar9287_first_tx_power *out){
    struct ar9287_board b;struct ar9287_ht20_power_table table;
    struct ar9287_olpc_reference ref[2];
    if(!out||gb!=1||ch<1||ch>11||
       !(ar9287_passive_mask(r)&(1u<<(ch-1))))return AR_FIRST_REGION;
    if(!ar9287_board_decode(r,&b)||b.tx_mask!=3)return AR_FIRST_BOARD;
    if(!ar9287_olpc_reference(r,ch,1,&ref[0]))return AR_FIRST_OLPC0;
    if(!ar9287_olpc_reference(r,ch,2,&ref[1]))return AR_FIRST_OLPC1;
    if(!ref[0].temp_slope||ref[0].xpd_mask!=ref[1].xpd_mask)return AR_FIRST_TEMP;
    /* World 0x65 WOR5_ETSIC has NO_CTL, not an ETSI-only row.
     * Use SD_NO_CTL mode intersection with explicit GB channel and EIRP
     * restrictions above. Never supply MAX_RATE_POWER for missing CTLs. */
    unsigned edge,bin=107+5*ch;
    if(!rate_edge(r,bin,0xe2,&edge))return AR_FIRST_CTL_OFDM;
    if(!rate_edge(r,bin,0xe1,&edge))return AR_FIRST_CTL_CCK;
    if(!rate_edge(r,bin,0xe5,&edge))return AR_FIRST_CTL_HT20;
    if(!ar9287_ht20_power_table(r,ch,1,0xe0,20,&table))return AR_FIRST_TARGET;
    struct ar9287_first_tx_power p={.channel=ch,.chain=1,.power=table.words[0]&63u};
    unsigned n=0,gains=0;
    for(int i=3;i>=0;i--)if(ref[0].xpd_mask&(1u<<i)){
        if(n<3)gains|=(unsigned)i<<(16+2*n);
        n++;
    }
    if(!n||p.power<=10||p.power>30)return AR_FIRST_TARGET;
    p.settings[p.count++]=(struct ar9287_reg_setting){0xa258,0,0x003fc000,gains|((n-1u)<<14)};
    for(unsigned i=0;i<2;i++){
        p.settings[p.count++]=(struct ar9287_reg_setting){0xa270+0x1000*i,0,0x03000000,0x03000000};
        /* Zero initial temperature delta, not a fake measured correction. */
        p.settings[p.count++]=(struct ar9287_reg_setting){0xa398+0x1000*i,0,0x00fffc00,
            (unsigned)ref[i].reference_half_dbm<<16};
    }
    static const unsigned regs[6]={0x9934,0x9938,0xa234,0xa238,0xa38c,0xa390};
    for(unsigned i=0;i<6;i++)
        p.settings[p.count++]=(struct ar9287_reg_setting){regs[i],0,0x3f3f3f3f,table.words[i]};
    /* TPC enabled; per-rate + descriptor limits also remain in force. */
    p.settings[p.count++]=(struct ar9287_reg_setting){0x993c,0,0x7f,0x40u|p.power};
    *out=p;return AR_FIRST_OK;
}
int ar9287_first_tx_power(const struct ar9287_rom *r,unsigned ch,unsigned gb,
    struct ar9287_first_tx_power *out){
    return ar9287_first_tx_check(r,ch,gb,out)==AR_FIRST_OK;
}
int ar9287_first_tx_write_allowed(const struct ar9287_first_tx_power *p,
    unsigned reg,uint32_t before,uint32_t after){
    if(!p||p->count!=AR9287_FIRST_TX_SETTINGS||before==UINT32_MAX)return 0;
    for(unsigned i=0;i<p->count;i++){
        const struct ar9287_reg_setting *s=&p->settings[i];
        if(reg==s->reg)return after==((before&~s->mask)|s->value);
    }
    return 0;
}
int ar9287_first_tx_stage(const struct ar9287_first_tx_power *p,
    const struct ar9287_ini_io *o,struct ar9287_ini_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_ini_trace){.phase=AR_INI_PREFLIGHT,.quarantine=1};
    if(!p||p->count!=AR9287_FIRST_TX_SETTINGS||!o||!o->safe||!o->read||
       !o->write||!o->flush||!o->isolate)return 0;
    struct ini_exec x={o,t};
    if(!ini_idle(&x,1)||!ini_check(&x,0x9860,0x10003,0))goto fail;
    t->phase=AR_INI_BOARD;
    for(unsigned i=0;i<p->count;i++){
        const struct ar9287_reg_setting *s=&p->settings[i];t->index=i;
        if(!ini_set(&x,s->reg,s->mask,s->value,0))goto fail;
    }
    t->phase=AR_INI_VERIFY;
    for(unsigned i=0;i<p->count;i++){
        const struct ar9287_reg_setting *s=&p->settings[i];t->index=i;
        if(!ini_check(&x,s->reg,s->mask,s->value))goto fail;
    }
    if(!ini_idle(&x,1)||!o->isolate(o->ctx)||!ini_safe(&x))goto fail;
    t->phase=AR_INI_DONE;t->isolated=1;t->quarantine=0;return 1;
fail:
    t->isolated=o->isolate(o->ctx)==1;return 0;
}
int ar9287_olpc_temp(const struct ar9287_olpc_reference *r,uint32_t detector,
                     unsigned fresh,uint32_t *field){
    if(!r||!field||fresh!=1||detector==UINT32_MAX||!(detector&1)||
       !r->initial_pdadc||r->initial_pdadc>=255||
       !r->temp_slope||r->temp_slope < -128||r->temp_slope > 127)return 0;
    unsigned sample=(detector>>1)&255u;
    if(!sample||sample==255)return 0;
    int delta=((int)sample-(int)r->initial_pdadc)*4/r->temp_slope;
    if(delta < -32||delta > 31)return 0;
    *field=((unsigned)delta&63u)<<10;return 1;
}

/* ath9k AR_PHY_TX_PWRCTRL4 (0xa264): PD_AVG_VALID bit 0,
 * PD_AVG_OUT bits 1..8. Ignore unrelated register bits for freshness.
 * This only derives a candidate; a later session must revalidate power. */
int ar9287_olpc_after_tx(const struct ar9287_olpc_reference *r,uint32_t before,
    uint32_t after,unsigned completed,unsigned isolated,uint32_t *field){
    if(completed!=1||isolated!=1||before==UINT32_MAX||
       (before&0x1ffu)==(after&0x1ffu))return 0;
    return ar9287_olpc_temp(r,after,1,field);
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

/* Linux ath/regd_common.h identifies 0x65 as WOR5_ETSIC; regd.c
 * ath_world_regdom_63_65 permits 2.4 GHz channels 1..13 (12/13 no IR).
 * Independent conservative receive-only policy for the observed Acer
 * 0x65/0x1f board. No country guess, channel 14, 5 GHz, TX or beacon hints.
 * Unrecognized EEPROM profiles fail closed. Calibration only intersects. */
unsigned ar9287_passive_mask(const struct ar9287_rom *rom){
    struct ar9287_survey s;
    if(!rom||rom->revision!=2||!ar9287_survey_plan(rom,&s)||
       s.regulatory[0]!=0x65||s.regulatory[1]!=0x1f)return 0;
    unsigned mask=0;
    for(unsigned i=0;i<s.count;i++)mask|=1u<<(s.channel[i]-1);
    return mask;
}

/* AR9287 1.2 inactive reset/PLL preparation; register semantics from
 * OpenBSD athn_reset and athn_init_pll / Linux ath9k hw.c.
 * Reject host-interface timeout recovery rather than resetting PCIe.
 * None of these writes activate the PHY or enable TX/RX. */
struct reset_exec {const struct ar9287_reset_io *io;struct ar9287_reset_trace *t;};
static int reset_read(struct reset_exec *x,unsigned reg,uint32_t *v){
    x->t->reg=reg;x->t->observed=UINT32_MAX;
    if(x->io->safe(x->io->ctx)!=1||x->io->read(x->io->ctx,reg,v)!=1)return 0;
    x->t->observed=*v;return *v!=UINT32_MAX;
}
static int reset_check(struct reset_exec *x,unsigned reg,uint32_t mask,uint32_t expected){
    uint32_t v;return reset_read(x,reg,&v)&&(v&mask)==expected;
}
static int reset_write(struct reset_exec *x,unsigned reg,uint32_t value){
    x->t->reg=reg;x->t->observed=UINT32_MAX;
    return x->io->safe(x->io->ctx)==1&&x->io->write(x->io->ctx,reg,value)==1;
}
static int reset_wait(struct reset_exec *x){
    return x->io->safe(x->io->ctx)==1&&x->io->wait(x->io->ctx)==1&&x->io->safe(x->io->ctx)==1;
}
static int reset_poll(struct reset_exec *x,unsigned reg,uint32_t mask,uint32_t expected){
    for(unsigned i=0;i<25;i++){
        uint32_t v;if(!reset_read(x,reg,&v))return 0;
        if((v&mask)==expected)return 1;
        if(i<24&&!reset_wait(x))return 0;
    }
    return 0;
}
int ar9287_reset_prepare(const struct ar9287_reset_io *o,struct ar9287_reset_trace *t){
    if(!t)return 0;
    *t=(struct ar9287_reset_trace){.phase=AR_PREP_PREFLIGHT,.quarantine=1};
    if(!o||!o->safe||!o->idle||!o->read||!o->write||!o->wait||!o->isolate)return 0;
    struct reset_exec x={o,t};
    if(o->safe(o->ctx)!=1||o->idle(o->ctx)!=1||
       !reset_check(&x,0x4020,UINT32_MAX,0x001812ff)||
       !reset_check(&x,0x7044,15,2)||!reset_check(&x,0x4028,0x3000,0)||
       !reset_check(&x,0x4000,0x103,0)||!reset_check(&x,0x7000,3,0))return 0;
    t->phase=AR_PREP_WAKE;
    if(!reset_write(&x,0x704c,3)||!reset_check(&x,0x704c,3,3)||
       !reset_wait(&x)||!reset_check(&x,0x7044,15,2))goto fail;
    t->phase=AR_PREP_AHB;
    if(!reset_write(&x,0x4000,1)||!reset_check(&x,0x4000,0x103,1))goto fail;
    t->phase=AR_PREP_MAC_ASSERT;
    if(!reset_write(&x,0x7000,1)||!reset_check(&x,0x7000,3,1)||!reset_wait(&x))goto fail;
    t->phase=AR_PREP_MAC_RELEASE;
    if(!reset_write(&x,0x7000,0)||!reset_poll(&x,0x7000,3,0)||
       !reset_write(&x,0x4000,0)||!reset_check(&x,0x4000,0x103,0))goto fail;
    t->phase=AR_PREP_PLL;
    if(!reset_write(&x,0x7014,0x142c)||!reset_wait(&x)||
       !reset_check(&x,0x7014,0xffff,0x142c)||
       !reset_write(&x,0x7048,2)||!reset_check(&x,0x7048,6,2)||
       !reset_write(&x,0x704c,3)||!reset_poll(&x,0x7044,15,2))goto fail;
    t->phase=AR_PREP_FINAL;
    if(!reset_check(&x,0x4028,0x3000,0)||o->idle(o->ctx)!=1||
       o->isolate(o->ctx)!=1||o->safe(o->ctx)!=1)goto fail;
    t->isolated=1;t->quarantine=0;t->phase=AR_PREP_DONE;t->reg=0;t->observed=0;return 1;
fail:
    /* Do not touch MMIO on a failed reset or lost ownership. BME was
     * never enabled; independently verify isolation and quarantine. */
    t->isolated=o->isolate(o->ctx)==1;return 0;
}

/* AR9002 receive-control register meanings checked against OpenBSD
 * athnreg.h, athn.c and ar5008.c (licenses in third_party/openbsd).
 * Deliberately separate execution from the not-yet-verified PHY setup. */
enum {
    RX_CR=0x0008,RX_DP=0x000c,RX_CFG=0x0014,RX_IER=0x0024,
    RX_CONFIG=0x0034,RX_Q_TXE=0x0840,RX_STA=0x8004,
    RX_FILTER=0x803c,RX_DIAG=0x8048,RX_OBS=0x806c,RX_PCU_STATE=0x01f00000,RX_PHYERR=0x810c,RX_FIFO=0x8114,RX_TIMER=0x8240,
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
       !rx_set(&x,RX_FIFO,UINT32_MAX,512)||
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
        /* Observe only MMIO, never CPU-read DMA-owned descriptors. Stop
         * input before the finite chain runs out; no live replenishment.
         * RXDP is a conservative pressure hint, not a completion count.
         * A zero pointer means no more reliably visible headroom. */
        if(b->count>AR9287_RX_TAIL_RESERVE){
            uint32_t dp;
            if(!rx_read(&x,RX_DP,&dp))goto fail;
            t->rx_dp=dp;t->rx_dp_valid=1;
            if(dp&&(dp<b->desc_phys||dp-b->desc_phys>=b->count*64u||(dp&63u)))goto fail;
            if(!dp||dp-b->desc_phys>=(b->count-AR9287_RX_TAIL_RESERVE)*64u){
                t->early_stop=1;break;
            }
        }
    }
    t->phase=AR_RX_STOP;
    /* ath9k setrxabort waits for the PCU receive state to go idle.
     * athn clears the receive filter before issuing RXD. Do not interpret
     * RXD as proof of stopped DMA: RXE must still clear. */
    if(!rx_set(&x,RX_DIAG,RX_NOACK|RX_BLOCK,RX_NOACK|RX_BLOCK))goto fail;
    int pcu_idle=0;
    for(unsigned i=0;i<100;i++){
        uint32_t obs;
        if(!rx_read(&x,RX_OBS,&obs))goto fail;
        if(!(obs&RX_PCU_STATE)){pcu_idle=1;break;}
        if(!rx_wait(&x))goto fail;
    }
    if(!pcu_idle||!rx_set(&x,RX_FILTER,UINT32_MAX,0)||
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
    if(!rx_drain(o)||!rx_guard(&x)||o->arena(o->ctx,b,d,buf)!=1||
       !rx_write(&x,RX_DP,0)||!rx_expect(&x,RX_DP,UINT32_MAX,0)||
       !rx_set(&x,RX_FILTER,UINT32_MAX,0))goto fail;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    t->phase=AR_RX_COLLECT;
    struct ar9287_scan_result result={0};
    if(!ar9287_rx_collect(b,d,buf,ch,&result))goto fail;
    if(t->early_stop)result.saturated=1;
    *out=result;t->phase=AR_RX_DONE;t->reg=0;t->observed=0;t->quarantine=0;
    return 1;
fail:
    /* Preserve primary diagnostics. Never write MMIO after guard loss.
     * Isolation alone does not prove the stopped engine or arena reusable. */
    t->isolated=o->set_master(o->ctx,0)==1;
    return 0;
}

/* AR9287 1.2 receiver-only frequency and calibration facts:
 * OpenBSD ar9280.c (ar9280_set_synth), ar5008.c, athn.c;
 * Linux ath9k v6.12 ar9002_phy.c and ar9002_calib.c checked for the
 * AR9287-specific ADC power-down exception. Independent bounded executor.
 * Copyright/ISC notices for OpenBSD material retained at file start. */
static int delta_word(uint32_t coeff,unsigned *exponent,unsigned *mantissa){
    if(!coeff)return 0;
    unsigned high=0;for(uint32_t v=coeff;v>1;v>>=1)high++;
    if(high<15||high>30)return 0;
    unsigned shift=high-14;
    unsigned mant=(coeff+(1u<<(shift-1)))>>shift;
    int exp=22-(int)high;
    if(mant>0x7fff||exp< -8||exp>7)return 0;
    *exponent=(unsigned)exp&15;*mantissa=mant;return 1;
}
int ar9287_channel_plan(const struct ar9287_rom *rom,unsigned ch,struct ar9287_channel *out){
    if(!rom||!out||rom->revision!=2||ch<1||ch>13)return 0;
    struct ar9287_survey s;
    if(!ar9287_survey_plan(rom,&s))return 0;
    unsigned mhz=0;
    for(unsigned i=0;i<s.count;i++)if(s.channel[i]==ch)mhz=s.mhz[i];
    if(!mhz)return 0;
    uint32_t coeff=(100u<<24)/mhz;
    unsigned e,m,se,sm;
    if(!delta_word(coeff,&e,&m)||!delta_word(9*coeff/10,&se,&sm))return 0;
    *out=(struct ar9287_channel){ch,mhz,rom->rx_mask,0x30000000u|((mhz<<16)/15),
        (m<<17)|(e<<13),(sm<<4)|se};
    return 1;
}
/* AR9287 modal spur entries start at byte 175 (96 + 79).
 * The peculiar AR5008 Viterbi negative-bin packing agrees in OpenBSD
 * ar5008.c and Linux ar5008_phy.c; implement it as indexed fields rather
 * than assuming a linear register layout. Absent spur explicitly clears
 * previous masks so a later channel cannot inherit stale mitigation. */
static unsigned spur_near(int a,int b,unsigned distance){
    int d=a-b;return d>-(int)distance&&d<(int)distance;
}
int ar9287_spur_plan(const struct ar9287_rom *r,unsigned ch,struct ar9287_spur_plan *out){
    struct ar9287_channel c;
    if(!out||!ar9287_channel_plan(r,ch,&c))return 0;
    struct ar9287_spur_plan p={0};
    for(unsigned i=0;i<5;i++){
        unsigned raw=r16(r,175+4*i);
        if(raw==0x8000)break;
        if(raw>2500)return 0;
        int offset=2300+(int)(raw/10)-(int)c.mhz;
        if(offset> -10&&offset<10){p.enabled=1;p.offset_mhz=offset;break;}
    }
    if(p.enabled){
        int off=p.offset_mhz,bin=off*320;
        p.timing11=0x40000000u|(((uint32_t)(off*2048/44)&0x3ffu)<<20)|
            ((uint32_t)(off*524288/10)&0xfffffu);
        int cur=-6000;
        for(unsigned group=0;group<4;group++){
            for(unsigned bit=0;bit<30;bit++,cur+=100)
                if(spur_near(cur,bin,100))p.pilot[group]|=1u<<bit;
            if(!cur)cur=100;
        }
        unsigned minus[62]={0},plus[62]={0};
        for(unsigned i=0;i<62;i++){
            plus[i]=spur_near((int)i*100,bin,75);
            if(i)minus[i]=spur_near(-(int)i*100,bin,75);
        }
        const uint8_t neg[4][16]={
            {46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61},
            {0,31,32,33,34,35,36,37,48,39,40,41,42,43,44,45},
            {16,16,18,18,20,20,22,22,24,24,25,26,27,28,29,30},
            {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15}
        };
        for(unsigned g=0;g<4;g++)for(unsigned j=0;j<16;j++)
            p.viterbi[g]|=minus[neg[g][j]]<<(30-2*j);
        for(unsigned g=0;g<4;g++){
            unsigned lo=1+15*g,count=g==3?16:15;
            for(unsigned j=0;j<count;j++)p.viterbi[4+g]|=plus[lo+j]<<(2*j);
        }
    }
    *out=p;return 1;
}
enum {
    P_ACTIVE=0x981c,P_MODE=0xa200,P_TURBO=0x9804,P_2040=0x8318,
    P_RXMASK=0x99a4,P_CALMASK=0xa39c,P_RFREQ=0x997c,P_RFGRANT=0x9c20,
    P_SYNTH=0x9874,P_DELAY=0x9914,P_TIMING3=0x9814,P_HALFGI=0x99d0,
    P_AGC=0x9860,P_CALMODE=0x99f0,P_IQ=0x9920,
    P_CAL=1,P_NF=2,P_NF_ENABLE=0x8000,P_FILTER_CAL=0x10000,P_NF_NO_UPDATE=0x20000,
    P_IQ_ENABLE=0x800,P_IQ_LOG=0xf000,P_IQ_START=0x10000
};
struct phy_exec {
    const struct ar9287_phy_io *io;
    struct ar9287_phy_trace *t;
    unsigned ch;
};
static int phy_safe(struct phy_exec *x){return x->io->safe(x->io->ctx,x->ch)==1;}
static int phy_read(struct phy_exec *x,unsigned reg,uint32_t *v){
    x->t->reg=reg;x->t->observed=UINT32_MAX;
    if(!phy_safe(x)||x->io->read(x->io->ctx,reg,v)!=1)return 0;
    x->t->observed=*v;return *v!=UINT32_MAX;
}
static int phy_check(struct phy_exec *x,unsigned reg,uint32_t mask,uint32_t expected){
    uint32_t v;return phy_read(x,reg,&v)&&(v&mask)==expected;
}
static int phy_write(struct phy_exec *x,unsigned reg,uint32_t v){
    x->t->reg=reg;x->t->observed=UINT32_MAX;
    return phy_safe(x)&&x->io->write(x->io->ctx,reg,v)==1;
}
static int phy_set(struct phy_exec *x,unsigned reg,uint32_t mask,uint32_t value){
    uint32_t v;
    return phy_read(x,reg,&v)&&phy_write(x,reg,(v&~mask)|value)&&phy_check(x,reg,mask,value);
}
static int phy_delay(struct phy_exec *x,unsigned us){
    return phy_safe(x)&&x->io->delay_us(x->io->ctx,us)==1&&phy_safe(x);
}
static int phy_idle(struct phy_exec *x){
    if(!phy_check(x,RX_CR,RX_ENABLE,0)||!phy_check(x,RX_IER,1,0)||
       !phy_check(x,RX_DIAG,RX_BLOCK|RX_NOACK|RX_UNSAFE_DIAG,RX_BLOCK|RX_NOACK)||
       !phy_check(x,RX_Q_TXE,0x3ff,0)||!phy_check(x,RX_STA,0x30000,0)||
       !phy_check(x,RX_TIMER,UINT32_MAX,0))return 0;
    for(unsigned i=0;i<10;i++)
        if(!phy_check(x,0x800+4*i,UINT32_MAX,0)||!phy_check(x,0xa00+4*i,3,0))return 0;
    return 1;
}
static int phy_poll(struct phy_exec *x,unsigned reg,uint32_t mask,uint32_t expected){
    for(unsigned i=0;i<10000;i++){
        uint32_t v;
        if(!phy_read(x,reg,&v))return 0;
        if((v&mask)==expected)return 1;
        if(i+1<10000&&!phy_delay(x,10))return 0;
    }
    return 0;
}
/* Require evidence a calibration actually began before trusting a
 * self-clearing completion bit. An unobservable/ignored trigger fails
 * closed in this model-only executor; do not mistake stale results for
 * calibration. Future hardware backend must validate fast completions. */
static int phy_trigger(struct phy_exec *x,unsigned reg,uint32_t bit){
    uint32_t v;
    return phy_read(x,reg,&v)&&!(v&bit)&&phy_write(x,reg,v|bit)&&
           phy_check(x,reg,bit,bit)&&phy_poll(x,reg,bit,0);
}
static int iq_coeff(uint32_t pi,uint32_t pq,uint32_t corr,uint16_t *word){
    if(!pi||!pq||pi==UINT32_MAX||pq==UINT32_MAX||corr==UINT32_MAX)return 0;
    uint32_t id=(pi/2+pq/2)/128,qd=pq/64;
    if(!id||!qd)return 0;
    /* Unsigned absolute value also handles INT32_MIN without signed UB. */
    unsigned neg=corr>>31;uint32_t magnitude=neg?0u-corr:corr;
    unsigned i=(magnitude/id)&63u;if(!neg)i=(0u-i)&63u;
    int64_t q=(int64_t)(pi/qd)-64;
    if(q>15)q=15;
    if(q< -16)q=-16;
    *word=(uint16_t)((i<<5)|((unsigned)q&31u));return 1;
}
static int phy_spur_apply(struct phy_exec *x,const struct ar9287_spur_plan *p){
    static const uint16_t pilot[4]={0x9980,0x9984,0xa3b0,0xa3b4};
    static const uint16_t chan[4]={0x9998,0x999c,0x99d4,0x99d8};
    static const uint16_t vit[8]={0x9900,0x9904,0x9908,0x990c,0x9988,0x998c,0x9990,0x9994};
    static const uint16_t mirror[8]={0xa3a0,0xa3a4,0xa3a8,0xa3ac,0xa3b8,0xa3bc,0xa3c0,0xa3c4};
    if(!phy_set(x,0xa22c,0x40,0)||!phy_set(x,P_IQ,0xf0000000,0)||
       !phy_set(x,0x994c,0x03ffffff,p->enabled?0x03ffff28u:0)||
       !phy_set(x,0x99a0,UINT32_MAX,p->timing11)||
       !phy_set(x,0x99c0,0xf0000000,0))return 0;
    for(unsigned i=0;i<4;i++)
        if(!phy_set(x,pilot[i],0x3fffffff,p->pilot[i])||
           !phy_set(x,chan[i],0x3fffffff,p->pilot[i]))return 0;
    for(unsigned i=0;i<8;i++)
        if(!phy_set(x,vit[i],UINT32_MAX,p->viterbi[i])||
           !phy_set(x,mirror[i],UINT32_MAX,p->viterbi[i]))return 0;
    return phy_set(x,P_IQ,0xf0000000,p->enabled?0xf0000000u:0);
}
static int phy_cold_idle(struct phy_exec *x){
    if(!phy_idle(x)||!phy_check(x,0x832c,7,0)||
       !phy_check(x,RX_DP,UINT32_MAX,0)||!phy_check(x,RX_CFG,0x1f,0))return 0;
    const unsigned irq[]={0x402c,0x4030,0x4034,0x403c};
    for(unsigned i=0;i<LEN(irq);i++)if(!phy_check(x,irq[i],UINT32_MAX,0))return 0;
    return 1;
}
static int phy_cold_stop(struct phy_exec *x){
    return phy_write(x,P_ACTIVE,0)&&phy_check(x,P_ACTIVE,1,0);
}
struct phy_receive {
    const struct ar9287_rx_io *io;
    const struct ar9287_rx_burst *burst;
    const struct ar9287_rx_desc *desc;
    const uint8_t *const *buffers;
    unsigned dwell;
    struct ar9287_rx_trace *trace;
    struct ar9287_scan_result result;
};
static int phy_run(const struct ar9287_rom *rom,unsigned ch,const struct ar9287_phy_io *o,
                   struct ar9287_phy_result *out,struct ar9287_phy_trace *t,int cold,struct phy_receive *receive,ar9287_first_tx_action transmit,void *txctx){
    if(!t)return 0;
    *t=(struct ar9287_phy_trace){.phase=AR_PHY_PREFLIGHT,.quarantine=1};
    struct ar9287_phy_result result={0};
    if(!out||!o||!o->safe||!o->prepared||!o->read||!o->write||
       !o->delay_us||!o->isolate||!ar9287_channel_plan(rom,ch,&result.channel))return 0;
    struct phy_exec x={o,t,ch};
    unsigned mask=result.channel.rx_mask;
    /* No radio writes until live authorization and safe prepared PHY. */
    if(!phy_safe(&x)||o->prepared(o->ctx,&result.channel)!=1||
       !phy_idle(&x)||!phy_check(&x,P_ACTIVE,1,cold?0:1)||
       !phy_check(&x,P_MODE,0x18f,4)||!phy_check(&x,P_TURBO,0x3ff,0x3c0)||
       !phy_check(&x,P_2040,1,0)||!phy_check(&x,P_RXMASK,7,mask)||
       !phy_check(&x,P_CALMASK,7,mask)||!phy_check(&x,P_RFREQ,1,0)||
       !phy_check(&x,P_RFGRANT,1,0)||!phy_check(&x,P_AGC,P_CAL|P_NF|P_FILTER_CAL,0)||
       !phy_check(&x,P_IQ,P_IQ_START,0))return 0;
    int requested=0,activated=0;
    if(cold){
        struct ar9287_spur_plan spur;
        if(!phy_cold_idle(&x)||!ar9287_spur_plan(rom,ch,&spur))return 0;
        /* Cold athn_init: slope and spur before set_synth, then baseband
         * activate + 100us and the RX delay. No hot-channel RF bus request. */
        t->phase=AR_PHY_SLOPE;
        if(!phy_set(&x,P_TIMING3,0xffffe000,result.channel.timing3)||
           !phy_set(&x,P_HALFGI,0x0007ffff,result.channel.halfgi))goto fail;
        t->phase=AR_PHY_SPUR;
        if(!phy_spur_apply(&x,&spur))goto fail;
    }else{
        t->phase=AR_PHY_RF_BUS;
        requested=1;
        if(!phy_write(&x,P_RFREQ,1)||!phy_check(&x,P_RFREQ,1,1)||
           !phy_poll(&x,P_RFGRANT,1,1))goto fail;
    }
    t->phase=AR_PHY_TUNE;
    /* AR9287 >=1.1 non-Japan CCK FIR constants; channel 14 is excluded. */
    if(!phy_set(&x,0xa1f4,UINT32_MAX,0x00fffeff)||
       !phy_set(&x,0xa1f8,UINT32_MAX,0x00f5f9ff)||
       !phy_set(&x,0xa1fc,UINT32_MAX,0xb79f6427)||
       !phy_set(&x,P_SYNTH,0x3fffffff,result.channel.synth))goto fail;
    uint32_t delay;
    if(!phy_read(&x,P_DELAY,&delay))goto fail;
    if(cold){
        if(!phy_cold_idle(&x)||!phy_check(&x,P_ACTIVE,1,0))goto fail;
        t->phase=AR_PHY_ACTIVATE;activated=1;
        if(!phy_write(&x,P_ACTIVE,1)||!phy_check(&x,P_ACTIVE,1,1)||
           !phy_delay(&x,100+(delay&0x3fff)/10))goto fail;
        t->rf_released=1;
    }else{
        if(!phy_delay(&x,100+(delay&0x3fff)/10))goto fail;
        t->phase=AR_PHY_RELEASE;
        if(!phy_write(&x,P_RFREQ,0)||!phy_check(&x,P_RFREQ,1,0)||
           !phy_poll(&x,P_RFGRANT,1,0))goto fail;
        requested=0;t->rf_released=1;
        t->phase=AR_PHY_SLOPE;
        if(!phy_set(&x,P_TIMING3,0xffffe000,result.channel.timing3)||
           !phy_set(&x,P_HALFGI,0x0007ffff,result.channel.halfgi)||!phy_idle(&x))goto fail;
    }
    t->phase=AR_PHY_AGC;
    /* AR9287 1.2 does NOT use legacy ADC_CTL OFF_PWDADC toggles. */
    if(!phy_set(&x,P_AGC,P_FILTER_CAL,P_FILTER_CAL)||
       !phy_trigger(&x,P_AGC,P_CAL)||!phy_set(&x,P_AGC,P_FILTER_CAL,0))goto fail;
    result.agc_done=1;
    t->phase=AR_PHY_NF;
    /* ENABLE_NF=0 + NF is a baseband NF load, not a measurement.
     * Acer channel 1 returned 0x000c0d20 in that mode: the load's
     * self-clearing trigger can finish before its first readback.
     * ath9k start_nfcal(update=true) enables measurement and permits
     * update. Require that mode, observed trigger and bounded completion;
     * do not accept a fast/ignored trigger or stale CCA as a measurement. */
    if(!phy_set(&x,P_AGC,P_NF_ENABLE|P_NF_NO_UPDATE,P_NF_ENABLE)||
       !phy_trigger(&x,P_AGC,P_NF)||
       !phy_check(&x,P_AGC,P_NF_ENABLE|P_NF_NO_UPDATE|P_NF,P_NF_ENABLE))goto fail;
    for(unsigned c=0;c<2;c++)if(mask&(1u<<c)){
        uint32_t v;if(!phy_read(&x,0x9864+0x1000*c,&v))goto fail;
        unsigned raw=(v>>20)&0x1ff;
        int nf=(int)(raw^0x100)-0x100;
        /* Conservative accepted reference range; noise outside it is not
         * certified, rather than substituted with a fake measurement. */
        if(nf< -127||nf> -97)goto fail;
        result.noise[c]=(int16_t)nf;
    }
    /* Return to one-shot idle mode before IQ and passive DMA. */
    if(!phy_set(&x,P_AGC,P_NF_ENABLE|P_NF_NO_UPDATE,0))goto fail;
    result.nf_done=1;
    t->phase=AR_PHY_IQ;
    if(receive||transmit){
        /* Passive RX uses the EEPROM factory IQ correction, as board
         * setup in ath9k and athn does before asynchronous IQ measurement.
         * Dynamic calibration may remain busy until reception is running;
         * do not wait with the receiver blocked or claim live IQ done.
         * Factory IQ is only for receive. The separate first-frame owner
         * independently stages TX power; it must not call this TX calibration. */
        struct ar9287_board board;
        if(!ar9287_board_decode(rom,&board)||board.rx_mask!=mask||
           !phy_check(&x,P_IQ,P_IQ_START,0)||
           !phy_set(&x,P_IQ,P_IQ_ENABLE,0))goto fail;
        for(unsigned c=0;c<2;c++)if(mask&(1u<<c)){
            result.iq[c]=board.iq_factory[c];
            if(!phy_set(&x,P_IQ+0x1000*c,0x7ff,result.iq[c]))goto fail;
        }
        result.iq_factory=1;
    }else{
        if(!phy_set(&x,P_IQ,P_IQ_ENABLE|P_IQ_LOG,10u<<12)||
           !phy_set(&x,P_CALMODE,UINT32_MAX,0)||!phy_trigger(&x,P_IQ,P_IQ_START))goto fail;
        for(unsigned c=0;c<2;c++)if(mask&(1u<<c)){
            uint32_t pi,pq,corr;
            if(!phy_read(&x,0x9c10+0x1000*c,&pi)||!phy_read(&x,0x9c14+0x1000*c,&pq)||
               !phy_read(&x,0x9c18+0x1000*c,&corr)||!iq_coeff(pi,pq,corr,&result.iq[c])||
               !phy_set(&x,P_IQ+0x1000*c,0x7ff,result.iq[c]))goto fail;
        }
        result.iq_done=1;
    }
    if(!phy_set(&x,P_IQ,P_IQ_ENABLE,P_IQ_ENABLE)||!phy_idle(&x)||
       !phy_check(&x,P_AGC,P_CAL|P_NF|P_FILTER_CAL|P_NF_ENABLE|P_NF_NO_UPDATE,0)||
       !phy_check(&x,P_IQ,P_IQ_START|P_IQ_ENABLE,P_IQ_ENABLE)||!phy_safe(&x))goto fail;
    if(receive||transmit)for(unsigned c=0;c<2;c++)if((mask&(1u<<c))&&
       !phy_check(&x,P_IQ+0x1000*c,0x7ff,result.iq[c]))goto fail;
    if(cold){
        if(receive){
            t->phase=AR_PHY_RECEIVE;
            if(!ar9287_rx_run(receive->io,receive->burst,receive->desc,receive->buffers,
                ch,receive->dwell,&receive->result,receive->trace))goto fail;
            t->rx_verified=1;
        }
        if(transmit){
            t->phase=AR_PHY_TRANSMIT;
            if(!transmit(txctx,&result)||!phy_check(&x,P_ACTIVE,1,0))goto fail;
            activated=0;t->phy_inactive=1;
        }
        t->phase=AR_PHY_DEACTIVATE;
        if(!phy_cold_idle(&x)||(activated&&!phy_cold_stop(&x)))goto fail;
        activated=0;t->phy_inactive=1;
    }
    if(o->isolate(o->ctx)!=1||!phy_safe(&x))goto fail;
    t->phase=AR_PHY_DONE;t->isolated=1;
    t->quarantine=0;t->reg=0;t->observed=0;*out=result;return 1;
fail:
    /* Never write after losing ownership. Release request only when safe;
     * preserve primary stage/readback and quarantine this entire session. */
    if(requested&&phy_safe(&x)){
        struct ar9287_phy_trace cleanup={0};struct phy_exec y={o,&cleanup,ch};
        if(phy_write(&y,P_RFREQ,0)&&phy_check(&y,P_RFREQ,1,0)&&
           phy_poll(&y,P_RFGRANT,1,0))t->rf_released=1;
    }
    if(cold&&activated&&phy_safe(&x)){
        struct ar9287_phy_trace cleanup={0};struct phy_exec y={o,&cleanup,ch};
        if(phy_cold_stop(&y))t->phy_inactive=1;
    }
    t->isolated=o->isolate(o->ctx)==1;return 0;
}
int ar9287_phy_run(const struct ar9287_rom *rom,unsigned ch,const struct ar9287_phy_io *o,
                   struct ar9287_phy_result *out,struct ar9287_phy_trace *t){
    return phy_run(rom,ch,o,out,t,0,0,0,0);
}
int ar9287_phy_cold_probe(const struct ar9287_rom *rom,unsigned ch,const struct ar9287_phy_io *o,
                          struct ar9287_phy_result *out,struct ar9287_phy_trace *t){
    return phy_run(rom,ch,o,out,t,1,0,0,0);
}

int ar9287_phy_first_tx(const struct ar9287_rom *rom,unsigned ch,const struct ar9287_phy_io *o,
    ar9287_first_tx_action action,void *ctx,struct ar9287_phy_result *out,struct ar9287_phy_trace *t){
    if(!action)return 0;
    return phy_run(rom,ch,o,out,t,1,0,action,ctx);
}
int ar9287_phy_rx_session(const struct ar9287_rom *rom,unsigned ch,const struct ar9287_phy_io *phy,
    const struct ar9287_rx_io *rx,const struct ar9287_rx_burst *b,const struct ar9287_rx_desc *d,
    const uint8_t *const *buf,unsigned dwell,struct ar9287_phy_result *cal,struct ar9287_phy_trace *pt,
    struct ar9287_scan_result *out,struct ar9287_rx_trace *rt){
    if(!pt||!rt)return 0;
    *pt=(struct ar9287_phy_trace){.phase=AR_PHY_PREFLIGHT,.quarantine=1};
    *rt=(struct ar9287_rx_trace){.phase=AR_RX_PREFLIGHT,.quarantine=1};
    if(!out||!cal||!rx||!rx->guard||!rx->read||!rx->write||!rx->set_master||
       !rx->drained||!rx->arena||!rx->wait||!plan_valid(b)||!d||!buf||!dwell||dwell>500)return 0;
    struct phy_receive r={.io=rx,.burst=b,.desc=d,.buffers=buf,.dwell=dwell,.trace=rt};
    if(!phy_run(rom,ch,phy,cal,pt,1,&r,0,0)){
        rt->quarantine=1;return 0;
    }
    *out=r.result;return 1;
}

/* No RF authorization inferred from EEPROM. A failed campaign is terminal;
 * the physical orchestrator must still shut down and quarantine on failure. */
void ar9287_series_abort(struct ar9287_scan_series *s){
    if(s){s->failed=1;zero(&s->cache,sizeof(s->cache));}
}
int ar9287_series_begin(const struct ar9287_rom *rom,unsigned mask,struct ar9287_scan_series *s){
    if(!s)return 0;
    zero(s,sizeof(*s));
    if(!mask||(mask&~0x1fffu)){ar9287_series_abort(s);return 0;}
    for(unsigned ch=1;ch<=13;ch++)if(mask&(1u<<(ch-1))){
        struct ar9287_channel c;
        if(!ar9287_channel_plan(rom,ch,&c)){ar9287_series_abort(s);return 0;}
    }
    struct ar9287_board board;
    if(!ar9287_board_decode(rom,&board)){ar9287_series_abort(s);return 0;}
    s->rx_mask=board.rx_mask;
    for(unsigned c=0;c<2;c++)s->iq_factory[c]=board.iq_factory[c];
    s->requested=mask;return 1;
}
int ar9287_series_record(struct ar9287_scan_series *s,unsigned ch,
    const struct ar9287_phy_result *phy,const struct ar9287_phy_trace *pt,
    const struct ar9287_scan_result *r,const struct ar9287_rx_trace *rt){
    if(!s||s->failed)return 0;
    if(ch<1||ch>13||!phy||!pt||!r||!rt||r==&s->cache)goto invalid;
    unsigned bit=1u<<(ch-1);
    if(!(s->requested&bit)||(s->completed&bit)||
       phy->channel.channel!=ch||phy->channel.mhz!=2412+5*(ch-1)||
       !phy->agc_done||!phy->nf_done||phy->iq_done||!phy->iq_factory||
       phy->channel.rx_mask!=s->rx_mask||
       pt->phase!=AR_PHY_DONE||!pt->isolated||!pt->rf_released||pt->quarantine||!pt->phy_inactive||!pt->rx_verified||
       rt->phase!=AR_RX_DONE||!rt->isolated||!rt->stopped||rt->quarantine||
       r->count>AR9287_AP_MAX||r->count>r->accepted||
       r->accepted>AR9287_RX_MAX||r->dropped>AR9287_RX_MAX||
       r->full>AR9287_RX_MAX||r->saturated>1||r->accepted+r->dropped+r->full>AR9287_RX_MAX)
        goto invalid;
    for(unsigned c=0;c<2;c++)if((s->rx_mask&(1u<<c))&&phy->iq[c]!=s->iq_factory[c])goto invalid;
    for(unsigned i=0;i<r->count;i++){
        const struct ar9287_ap *a=&r->aps[i];
        unsigned any=0;
        for(unsigned j=0;j<6;j++)any|=a->bssid[j];
        if(!any||(a->bssid[0]&1)||a->channel!=ch||a->ssid_len>AR9287_SSID_MAX||
           (a->security&~(AR9287_PRIVACY|AR9287_RSN|AR9287_WPA))||
           a->wpa2_psk_ccmp>1||
           (a->wpa2_psk_ccmp&&!(a->security&AR9287_RSN))||
           ((a->security&(AR9287_RSN|AR9287_WPA))&&!(a->security&AR9287_PRIVACY)))
            goto invalid;
        for(unsigned j=0;j<i;j++)if(equal(a->bssid,r->aps[j].bssid,6))goto invalid;
    }
    /* Channel is part of the AP key. Each channel runs once, each report
     * contains distinct BSSIDs. Preserve total accepted/dropped frames;
     * full additionally counts distinct entries not stored in the list. */
    s->cache.accepted+=r->accepted;s->cache.dropped+=r->dropped;s->cache.full+=r->full;
    s->cache.saturated+=r->saturated;
    for(unsigned i=0;i<r->count;i++){
        if(s->cache.count==AR9287_AP_MAX)s->cache.full++;
        else s->cache.aps[s->cache.count++]=r->aps[i];
    }
    s->completed|=bit;
    return 1;
invalid:
    ar9287_series_abort(s);return 0;
}
int ar9287_series_publish(const struct ar9287_scan_series *s,struct ar9287_scan_result *out){
    if(!s||!out||s->failed||!s->requested||s->completed!=s->requested)return 0;
    *out=s->cache;return 1;
}

/* Advance at most one channel, only from a fresh full policy mask. This
 * yields to desktop and Ethernet between independently isolated sessions.
 * Terminal failure/cancel clears the unpublished list and never retries. */
int ar9287_campaign_start(const struct ar9287_rom *rom,struct ar9287_campaign *c){
    if(!c||c->state!=AR_CAMPAIGN_IDLE)return 0;
    if(!ar9287_series_begin(rom,ar9287_passive_mask(rom),&c->series)){
        c->state=AR_CAMPAIGN_FAILED;return 0;
    }
    c->state=AR_CAMPAIGN_RUNNING;return 1;
}
void ar9287_campaign_cancel(struct ar9287_campaign *c){
    if(c&&c->state==AR_CAMPAIGN_RUNNING){
        ar9287_series_abort(&c->series);c->state=AR_CAMPAIGN_FAILED;
    }
}
enum ar9287_campaign_state ar9287_campaign_step(const struct ar9287_rom *rom,
    struct ar9287_campaign *c,ar9287_channel_receiver receive,void *ctx){
    if(!c)return AR_CAMPAIGN_FAILED;
    if(c->state!=AR_CAMPAIGN_RUNNING)return c->state;
    if(!receive||ar9287_passive_mask(rom)!=c->series.requested)goto fail;
    unsigned remaining=c->series.requested&~c->series.completed;
    if(!remaining||c->attempted>=13)goto fail;
    unsigned ch=1;
    while(!(remaining&1u)){remaining>>=1;ch++;}
    c->channel=ch;c->attempted++;
    c->phy=(struct ar9287_phy_trace){0};c->rx=(struct ar9287_rx_trace){0};
    struct ar9287_phy_result cal={0};struct ar9287_scan_result result={0};
    if(receive(ctx,rom,ch,c->series.requested,&cal,&c->phy,&result,&c->rx)!=1||
       !ar9287_series_record(&c->series,ch,&cal,&c->phy,&result,&c->rx))goto fail;
    if(c->series.completed==c->series.requested)c->state=AR_CAMPAIGN_DONE;
    return c->state;
fail:
    ar9287_campaign_cancel(c);return c->state;
}
