#include "bcm57785-control.h"

#define MI_READ 0x28000000u
#define MI_WRITE 0x24000000u
#define PHY_ADDRESS 1u

static int read_reg(struct bcm_control *c,unsigned reg,uint32_t *v){
    if(!c->read(c->ctx,reg,v)||*v==UINT32_MAX){c->fault=1;return 0;}
    return 1;
}
static int write_reg(struct bcm_control *c,unsigned reg,uint32_t v){
    if(!c->write(c->ctx,reg,v)){c->fault=1;return 0;}
    return 1;
}
/* Every wait is bounded even if a clock is broken. The delay callback must
 * provide a real microsecond delay before this is used on hardware. */
static int wait_idle(struct bcm_control *c,uint32_t *v){
    for(unsigned i=0;i<200;i++){
        if(!read_reg(c,BCM_MI_COMM,v))return 0;
        if(!(*v&BCM_MI_BUSY))return 1;
        c->delay_us(c->ctx,10);
    }
    c->fault=1;return 0;
}
static int mode_set(struct bcm_control *c,uint32_t mode){
    uint32_t v;
    if(!write_reg(c,BCM_MI_MODE,mode)||!read_reg(c,BCM_MI_MODE,&v))return 0;
    if((v&BCM_MI_POLL)!=(mode&BCM_MI_POLL)){c->fault=1;return 0;}
    c->delay_us(c->ctx,80);
    return 1;
}
static int phy_transaction(struct bcm_control *c,unsigned reg,uint16_t *data,int writing){
    uint32_t mode,v;
    if(!c||c->fault||!c->read||!c->write||!c->delay_us||!data||reg>31)return 0;
    if(!read_reg(c,BCM_MI_MODE,&mode))return 0;
    /* Stop autopoll before waiting for any in-flight cycle. Never overwrite
     * a busy command or resume autopoll on uncertain completion. */
    if((mode&BCM_MI_POLL)&&!mode_set(c,mode&~BCM_MI_POLL))return 0;
    if(!wait_idle(c,&v))return 0;
    uint32_t cmd=(writing?MI_WRITE:MI_READ)|(PHY_ADDRESS<<21)|(reg<<16);
    if(writing)cmd|=*data;
    if(!write_reg(c,BCM_MI_COMM,cmd))return 0;
    c->delay_us(c->ctx,10);
    if(!wait_idle(c,&v))return 0;
    c->delay_us(c->ctx,10);
    if(!read_reg(c,BCM_MI_COMM,&v)||(v&BCM_MI_BUSY)){c->fault=1;return 0;}
    /* Read-fail means the completed read produced no PHY response. */
    int ok=writing||!(v&BCM_MI_FAILED);
    if((mode&BCM_MI_POLL)&&!mode_set(c,mode))return 0;
    if(!writing&&ok)*data=(uint16_t)v;
    return ok;
}
int bcm_phy_read(struct bcm_control *c,unsigned reg,uint16_t *v){
    return phy_transaction(c,reg,v,0);
}
int bcm_phy_write(struct bcm_control *c,unsigned reg,uint16_t v){
    return phy_transaction(c,reg,&v,1);
}
int bcm_phy_link_read(struct bcm_control *c,struct bcm_phy_link *out){
    uint16_t hi,lo,bmcr,bmsr,first,a,b,g=0,h=0,check;
    struct bcm_phy_link r={0};
    if(!out||!bcm_phy_read(c,2,&hi)||!bcm_phy_read(c,3,&lo)||
       !hi||hi==UINT16_MAX||lo==UINT16_MAX||
       !bcm_phy_read(c,0,&bmcr)||!bcm_phy_read(c,1,&first)||
       !bcm_phy_read(c,1,&bmsr)||bmsr==UINT16_MAX)return 0;
    r.id=((uint32_t)hi<<16)|lo;
    /* No resolved link during PHY reset, isolate, powerdown or loopback. */
    if(!(bmcr&0xcc00u)&&(bmsr&4u)){
        r.link_up=1;
        if(!(bmcr&0x1000u)){
            unsigned speed=bmcr&0x2040u;
            if(speed!=0x2040u){
                r.mbps=speed==0x40u?1000:speed==0x2000u?100:10;
                r.full_duplex=!!(bmcr&0x100u);r.resolved=1;
            }
        } else if((bmsr&0x28u)==0x28u&&!(bmsr&0x10u)){
            if(!bcm_phy_read(c,4,&a)||!bcm_phy_read(c,5,&b))return 0;
            if((bmsr&0x100u)&&(!bcm_phy_read(c,9,&g)||!bcm_phy_read(c,10,&h)))return 0;
            /* Require IEEE selector, partner acknowledge, no remote or
             * master/slave fault. Don't guess parallel-detected speed. */
            if(a!=UINT16_MAX&&b!=UINT16_MAX&&g!=UINT16_MAX&&h!=UINT16_MAX&&
               (a&31u)==1u&&(b&31u)==1u&&(b&0x4000u)&&!(b&0x2000u)&&!(h&0x8000u)){
                uint16_t common=a&b;
                if((g&0x200u)&&(h&0x800u)){r.mbps=1000;r.full_duplex=1;}
                else if((g&0x100u)&&(h&0x400u)){r.mbps=1000;}
                else if(common&0x100u){r.mbps=100;r.full_duplex=1;}
                else if(common&0x200u){/* unsupported 100BASE-T4 */}
                else if(common&0x80u){r.mbps=100;}
                else if(common&0x40u){r.mbps=10;r.full_duplex=1;}
                else if(common&0x20u){r.mbps=10;}
                r.resolved=r.mbps!=0;
            }
        }
    }
    /* A latch-low transition during negotiation invalidates this sample. */
    if(r.link_up){
        if(!bcm_phy_read(c,1,&check)||check==UINT16_MAX)return 0;
        if(!(check&4u)||(r.resolved&&(bmcr&0x1000u)&&((check&0x30u)!=0x20u))){
            r.link_up=0;r.resolved=0;r.mbps=0;r.full_duplex=0;
        }
    }
    *out=r;return 1;
}
int bcm_probe_decode(uint32_t command,uint32_t bar0,uint32_t bar1,uint64_t *base){
    if(!base||command==UINT32_MAX||!(command&2u)||bar0==UINT32_MAX)return 0;
    /* Standard 64 KiB MMIO aperture. Bit 3 describes prefetchability,
     * not base address or memory type. Keep the mapping uncacheable.
     * No destructive BAR sizing or changes to PCI decode state.
     * Accept only 32-bit and 64-bit memory BARs (not I/O, legacy
     * below-1MiB, or reserved types). BAR1 is upper address only
     * for a 64-bit BAR; otherwise it is a separate resource. */
    unsigned type=bar0&7u;
    if(type!=0u&&type!=4u)return 0;
    uint64_t v=(uint64_t)(bar0&~15u);
    if(type==4u)v|=(uint64_t)bar1<<32;
    /* All 64 KiB must fit the existing sub-4GiB MMIO window.
     * No truncation, high mapping, or relaxation of VM safeguards. */
    if(v<UINT64_C(0x80000000)||(v&0xffffu)||
       v>UINT64_C(0xffff0000))return 0;
    *base=v;return 1;
}
int bcm_probe_read(struct bcm_control *c,struct bcm_probe *p){
    uint32_t a,b,mode,mi,tx;
    if(!p||!c||c->fault||!c->read||
       !read_reg(c,0x410,&a)||!read_reg(c,0x414,&b)||
       !read_reg(c,BCM_MI_MODE,&mode)||!read_reg(c,0x450,&mi)||
       !read_reg(c,0x460,&tx))return 0;
    p->mac[0]=(uint8_t)(a>>8);p->mac[1]=(uint8_t)a;
    for(unsigned i=0;i<4;i++)p->mac[2+i]=(uint8_t)(b>>(24-8*i));
    unsigned any=0;for(unsigned i=0;i<6;i++)any|=p->mac[i];
    p->mac_valid=any&&!(p->mac[0]&1u);
    p->mi_mode=mode;p->mi_status=mi;p->tx_status=tx;
    return 1;
}

/* IEEE 802.3 Clause 22 link-only bringup. Register values and the choice
 * of CPMU MDIO clock were cross-checked against Linux v6.12 tg3.c/tg3.h
 * (GPL-2.0); no Linux implementation or firmware is incorporated.
 * The platform must isolate the host interface before calling this. */
int bcm_phy_start(struct bcm_control *c,struct bcm_link_result *r){
    uint32_t mode;
    uint16_t hi,lo,bmcr,bmsr,ext,check;
    if(!r)return 0;
    *r=(struct bcm_link_result){.stage=BCM_LINK_MDIO};
    if(!c||c->fault||!c->read||!c->write||!c->delay_us||
       !read_reg(c,BCM_MI_MODE,&mode))return 0;
    /* BCM57765-class CPMU: select its 500 kHz constant, no autopoll. */
    if(!mode_set(c,0x8000u)||!read_reg(c,BCM_MI_MODE,&mode)||mode!=0x8000u)
        return 0;
    r->stage=BCM_LINK_PHY_ID;
    if(!bcm_phy_read(c,2,&hi)||!bcm_phy_read(c,3,&lo))return 0;
    r->raw_phy=((uint32_t)hi<<16)|lo;
    /* Raw Clause 22 ID for the internal BCM57765-family copper PHY.
     * Do not issue undocumented commands to an unrecognised PHY. */
    if((r->raw_phy&0xfffffff0u)!=0x03625e40u)return 0;
    if(!bcm_phy_read(c,0,&bmcr))return 0;
    r->initial_bmcr=bmcr;
    r->stage=BCM_LINK_RESET;
    if(bmcr==UINT16_MAX||!bcm_phy_write(c,0,0x8000u))return 0;
    unsigned i;
    for(i=0;i<50;i++){
        c->delay_us(c->ctx,10000);
        if(!bcm_phy_read(c,0,&bmcr)||bmcr==UINT16_MAX)return 0;
        if(!(bmcr&0x8000u))break;
    }
    if(i==50)return 0;
    c->delay_us(c->ctx,1000);
    /* Clear the internal PHY's auxiliary low-power/isolation shadow.
     * Standard negotiation below also clears BMCR powerdown/loopback. */
    if(!bcm_phy_write(c,0x18,2u))return 0;
    r->stage=BCM_LINK_ADVERTISE;
    if(!bcm_phy_read(c,1,&check)||!bcm_phy_read(c,1,&bmsr)||
       bmsr==UINT16_MAX||(bmsr&0x108u)!=0x108u||
       !bcm_phy_read(c,15,&ext)||ext==UINT16_MAX)return 0;
    uint16_t adv=(uint16_t)(1u|((bmsr>>6)&0x1e0u));
    uint16_t gig=(ext&0x2000u)?0x200u:0;
    if(adv==1u&&!gig)return 0;
    if(!bcm_phy_write(c,4,adv)||!bcm_phy_read(c,4,&check)||check!=adv||
       !bcm_phy_write(c,9,gig)||!bcm_phy_read(c,9,&check)||check!=gig||
       !bcm_phy_write(c,0,0x1200u))return 0;
    r->stage=BCM_LINK_WAIT;
    if(!bcm_phy_read(c,0,&check)||check==UINT16_MAX||
       (check&0xdc00u)!=0x1000u)return 0;
    for(i=0;i<40;i++){
        c->delay_us(c->ctx,100000);
        if(!bcm_phy_link_read(c,&r->link))return 0;
        if(r->link.link_up&&r->link.resolved){
            r->stage=BCM_LINK_UP;return 1;
        }
    }
    r->stage=BCM_LINK_DOWN;return 1;
}
