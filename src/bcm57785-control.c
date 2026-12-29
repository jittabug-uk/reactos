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
int bcm_phy_wait_link(struct bcm_control *c,uint32_t expected_id,unsigned samples,struct bcm_phy_link *out){
    if(!c||!out||!c->delay_us||!samples||samples>80||
       (expected_id&0xfffffff0u)!=0x03625e40u)return 0;
    for(unsigned i=0;i<samples;i++){
        c->delay_us(c->ctx,100000);
        if(!bcm_phy_link_read(c,out)||out->id!=expected_id)return 0;
        if(out->link_up&&out->resolved)return 1;
    }
    return 1; /* valid PHY, no negotiated carrier yet */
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
    if(!bcm_phy_wait_link(c,r->raw_phy,40,&r->link))return 0;
    r->stage=r->link.link_up&&r->link.resolved?BCM_LINK_UP:BCM_LINK_DOWN;
    return 1;
}

/* Register facts: Linux v6.12 tg3.h MAC_MODE and NIC_SRAM_DATA_CFG.
 * The original Ninja gate required the explicit copper bit, but zero
 * means unspecified, not fiber. Actual copper ID is still checked
 * before any PHY register is written. Never permit ASF/APE, active DMA,
 * active MAC data engines or resets. RX/TX wake-only activity may be
 * stopped after the PCI command register is isolated. */
static int own_refuse(struct bcm_own_detail *d,enum bcm_own_reason reason,
                      uint32_t reg,uint32_t value){
    *d=(struct bcm_own_detail){reason,reg,value};return 0;
}
int bcm_own_check(const struct bcm_own_sample *s,int isolated,
                  int check_firmware,struct bcm_own_detail *d){
    if(!s||!d)return 0;
    *d=(struct bcm_own_detail){0};
    /* TG3 and BGE define these as host APE write permissions, not
     * firmware ownership. Both exclude BCM57785 from their APE BAR2
     * hardware lists. On the verified B0 ASIC, SHMEM alone is harmless
     * to this host-only path: no APE address is accessed or permission
     * granted. Keep the other permissions and unknown ASICs fail-closed.
     * Firmware metadata, MAC management and DMA checks below still apply. */
    const uint32_t ape_control=0x00010000u,ape_shared=0x00020000u,
                   ape_program=0x00040000u;
    uint32_t permissions=s->state&(ape_control|ape_shared|ape_program);
    if(s->state==UINT32_MAX||
       (permissions&&!(s->asic==0x57785100u&&permissions==ape_shared)))
        return own_refuse(d,BCM_OWN_APE,0x70,s->state);
    if(s->pci_window)return own_refuse(d,BCM_OWN_WINDOW,0x7c,s->pci_window);
    if(s->mmio_window)return own_refuse(d,BCM_OWN_WINDOW,0x7c,s->mmio_window);
    /* Host DMA, coalescing, delivery engines and resets are never cleared
     * forcibly. Refuse any ambiguous register read before side effects. */
    if(s->mac==UINT32_MAX||(s->mac&0x18f00001u))
        return own_refuse(d,BCM_OWN_MAC,0x400,s->mac);
    if(s->rx==UINT32_MAX||(s->rx&(isolated?3u:1u)))
        return own_refuse(d,BCM_OWN_RX,0x468,s->rx);
    if(s->tx==UINT32_MAX||(s->tx&(isolated?3u:1u)))
        return own_refuse(d,BCM_OWN_TX,0x45c,s->tx);
    if(s->coal==UINT32_MAX||(s->coal&3u))
        return own_refuse(d,BCM_OWN_COAL,0x3c00,s->coal);
    if(s->read_dma==UINT32_MAX||(s->read_dma&3u))
        return own_refuse(d,BCM_OWN_READ_DMA,0x4800,s->read_dma);
    if(s->write_dma==UINT32_MAX||(s->write_dma&3u))
        return own_refuse(d,BCM_OWN_WRITE_DMA,0x4c00,s->write_dma);
    if(isolated&&(s->mac&0x010c0000u))
        return own_refuse(d,BCM_OWN_MAC,0x400,s->mac);
    if(check_firmware){
        if(s->signature!=0x4b657654u)
            return own_refuse(d,BCM_OWN_SRAM,0xb54,s->signature);
        if(s->config==UINT32_MAX||(s->config&0x200080u)||
           (s->config&0x30u)>=0x20u)
            return own_refuse(d,BCM_OWN_CONFIG,0xb58,s->config);
    }
    return 1;
}
/* Before enabling standard register word order, evaluate both snapshots.
 * Build 54 reported 0x1003 only after the original DMA gate passed, i.e.
 * the alternate interpretation of 0x10030000. TG3 defines the latter
 * high bits as IPv6 LSO and FIFO burst configuration, not engine enable.
 * This narrow result authorizes PCI isolation and ACCESS SETUP ONLY;
 * it is never an ownership or DMA-idle result. All later gates are strict. */
int bcm_pre_access_check(const struct bcm_own_sample *s,uint32_t host,
                         uint32_t selector,uint32_t mirror,struct bcm_own_detail *d){
    if(!bcm_own_check(s,0,0,d))return 0;
    if(host&8u)return 1;
    struct bcm_own_sample alt=*s;
    uint32_t *mode[]={&alt.mac,&alt.rx,&alt.tx,&alt.coal,
                     &alt.read_dma,&alt.write_dma};
    for(unsigned i=0;i<6;i++)*mode[i]=(*mode[i]<<16)|(*mode[i]>>16);
    if(bcm_own_check(&alt,0,0,d))return 1;
    if(d->reason!=BCM_OWN_READ_DMA||s->asic!=0x57785100u||
       (s->state&~2u)!=0xf002ff04u||host!=0xf1000000u||
       selector!=0x50u||!bcm_reg_selector_known(selector,mirror)||
       s->read_dma!=0x10030000u||alt.read_dma!=0x1003u)return 0;
    /* Re-evaluate every other alternate-order gate, especially WDMA,
     * which appears after RDMA in the original predicate. */
    alt.read_dma=0;
    if(!bcm_own_check(&alt,0,0,d))return 0;
    return 2;
}

/* Read two allowed bootcode SRAM words via the host memory-window
 * selector. Never write SRAM data. The caller serializes access and
 * validates DMA/management conditions before attempting the selector.
 * A failed transaction still attempts to restore the zero selector. */
int bcm_sram_config_read(struct bcm_control *c,unsigned reg,uint32_t *v){
    uint32_t initial,observed,data;
    if(!c||!v||c->fault||!c->read||!c->write||
       (reg!=0xb54u&&reg!=0xb58u)||
       !c->read(c->ctx,0x7c,&initial)||initial!=0)return 0;
    int ok=c->write(c->ctx,0x7c,reg)&&
           c->read(c->ctx,0x7c,&observed)&&observed==reg&&
           c->read(c->ctx,0x84,&data)&&data!=UINT32_MAX&&
           c->read(c->ctx,0x7c,&observed)&&observed==reg;
    int restored=c->write(c->ctx,0x7c,0)&&
                 c->read(c->ctx,0x7c,&observed)&&observed==0;
    if(!ok||!restored){c->fault=1;return 0;}
    *v=data;return 1;
}



/* TG3/BGE host control: register word swap, indirect access and interrupt
 * mask. Do not grant PCI-state/clock write access or replay clear-INT.
 * Other byte/word swap modes are ambiguous to this little-endian path. */
int bcm_host_access_plan(uint32_t before,uint32_t *after){
    if(!after||before==UINT32_MAX||(before&0x44u))return 0;
    *after=(before&~1u)|0x8au;
    return 1;
}
/* Build 53 B0: a firmware-left indirect register selector of 0x50.
 * Only allow a zero or matching passive mirror before clearing it.
 * A zero PCI selector with a nonzero MMIO mirror is ambiguous. */
int bcm_reg_selector_known(uint32_t pci,uint32_t mmio){
    return (pci==0&&mmio==0)||(pci==0x50u&&(mmio==0||mmio==0x50u));
}
/* PCI_STATE_INT_NOT_ACTIVE is a status bit, not a permission. Masking
 * the device interrupt may change it; all other state bits must agree. */
int bcm_host_state_same(uint32_t before,uint32_t after){
    return before!=UINT32_MAX&&after!=UINT32_MAX&&
           ((before^after)&~2u)==0;
}
int bcm_cfg_cycle(const struct bcm_cfg_ports *p,uint32_t address,int write,
                  uint32_t expected,uint32_t value,uint32_t *observed){
    unsigned reg=address&0xfcu;
    uint32_t plan;
    if(!p||!p->in||!p->out||!observed||
       (address&0xff000003u)!=0x80000000u||
       (reg!=0x68&&reg!=0x70&&reg!=0x78&&reg!=0x7c&&reg!=0x84))return 0;
    if(write){
        if(reg==0x68){
            if(!bcm_host_access_plan(expected,&plan)||value!=plan)return 0;
        }else if(reg==0x78){
            if(expected!=0x50u||value!=0)return 0;
        }else if(reg==0x7c){
            if(!((expected==0&&(value==0xb54||value==0xb58))||
                 (value==0&&(expected==0||expected==0xb54||expected==0xb58))))return 0;
        }else return 0;
    }
    uint32_t saved=p->in(p->ctx,0xcf8),actual=UINT32_MAX;
    p->out(p->ctx,0xcf8,address);
    int ok=p->in(p->ctx,0xcf8)==address;
    if(ok){
        actual=p->in(p->ctx,0xcfc);
        ok=p->in(p->ctx,0xcf8)==address;
        if(ok&&write){
            ok=actual==expected;
            if(ok){
                p->out(p->ctx,0xcfc,value);
                actual=p->in(p->ctx,0xcfc);
                ok=p->in(p->ctx,0xcf8)==address&&
                   (reg==0x68?(actual&~1u)==value:actual==value);
            }
        }
    }
    p->out(p->ctx,0xcf8,saved);
    int restored=p->in(p->ctx,0xcf8)==saved;
    ok=ok&&restored;
    *observed=actual;
    return ok&&actual!=UINT32_MAX;
}



int bcm_owned_sram_cycle(const struct bcm_cfg_ports *p,uint32_t base,
    unsigned offset,int write,uint32_t *value){
    int mailbox=offset==0xb50u,tx=offset>=0x100u&&offset<0x120u,
        ret=offset>=0x200u&&offset<0x240u;
    if(!p||!p->in||!p->out||!value||(base&0xff0000ffu)!=0x80000000u||
       (offset&3u)||(!mailbox&&!tx&&!ret)||(write&&mailbox&&*value!=0x4b657654u))return 0;
    uint32_t saved=p->in(p->ctx,0xcf8),sel=base|0x7cu,data=base|0x84u;
    uint32_t got=UINT32_MAX;
    p->out(p->ctx,0xcf8,sel);
    int ok=p->in(p->ctx,0xcf8)==sel&&p->in(p->ctx,0xcfc)==0;
    int selected=ok;
    if(ok){
        p->out(p->ctx,0xcfc,offset);
        ok=p->in(p->ctx,0xcf8)==sel&&p->in(p->ctx,0xcfc)==offset;
    }
    if(ok){
        p->out(p->ctx,0xcf8,data);
        ok=p->in(p->ctx,0xcf8)==data;
        if(ok&&write)p->out(p->ctx,0xcfc,*value);
        if(ok){got=p->in(p->ctx,0xcfc);ok=p->in(p->ctx,0xcf8)==data&&got!=UINT32_MAX&&(!write||got==*value);}
    }
    if(selected){
        p->out(p->ctx,0xcf8,sel);
        int at=p->in(p->ctx,0xcf8)==sel;
        uint32_t cur=at?p->in(p->ctx,0xcfc):UINT32_MAX;
        if(at&&(cur==offset||cur==0)){
            if(cur)p->out(p->ctx,0xcfc,0);
            ok=ok&&p->in(p->ctx,0xcf8)==sel&&p->in(p->ctx,0xcfc)==0;
        }else ok=0; /* unexpected selector: no writes */
    }
    p->out(p->ctx,0xcf8,saved);ok=ok&&p->in(p->ctx,0xcf8)==saved;
    if(ok)*value=got;
    return ok;
}
