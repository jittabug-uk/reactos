#include "bcm57785-hw.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct bcm_dma dma;
static struct bcm_hw h;
static struct network_link link;
static const uint8_t mac[6]={2,0,0,0,0,1};
static const uint32_t base=0x200000;
struct model {
    uint32_t mmio[0x7000/4],sram[0x300/4],status[8];
    unsigned writes,rx_writes;
    unsigned stop_after,drop_write;
    int live,offline,managed;
    unsigned enabled,disabled,enabled_at;
    uint32_t wdma_extra,wdma_drop,wdma_status,wdma_last;
    int wdma_stops_exact,wdma_stuck_stop,wdma_unreadable;
    uint32_t last_reg,last_value,failed_reg,failed_value;
    unsigned failure_records;
    unsigned watermark_zero,watermark_invalid,watermark_unreadable;
    unsigned watermark_writes,manager_reads,manager_delay,ftq_reads,ftq_delay;
    uint32_t manager_status,manager_extra,manager_drop;
    int ftq_stuck,manager_stuck,ftq_asserted,ftq_deasserted,manager_lost;
    unsigned waits;
    int jumbo_bit0_clear,jumbo_fault;
    uint32_t jumbo_value,jumbo_last_write;
    unsigned jumbo_writes,jumbo_nic_writes;
    unsigned drift_reg;
    enum bcm_space drift_space;
    uint32_t drift_value,hc_pre_status,hc_live_status;
    unsigned replenish_zero,replenish_invalid,replenish_unreadable,replenish_writes;
    unsigned hc_idle_writes,hc_status_address_writes;
    unsigned rx_fault_reg;
    uint32_t rx_fault_value;
    unsigned seed_writes,seed_override,seed_reads,seed_read_fail,seed_write_fail,seed_lose_guard;
    uint32_t seed_initial,seed_final,seed_first,seed_last;
    unsigned stats_reg,stats_override,stats_reads;
    uint32_t stats_initial,stats_final;
    unsigned lag_reg,lag_reads,lag_count;
    uint32_t lag_extra,sbd_extra,sbd_last;
    int sbd_stuck_stop,stack_drop;
};
static struct model m;
static uint32_t *reg(struct model *p,enum bcm_space s,unsigned r){
    assert(!(r&3));
    if(s==BCM_MMIO){assert(r<sizeof(p->mmio));return &p->mmio[r/4];}
    assert(s==BCM_SRAM&&r<sizeof(p->sram));return &p->sram[r/4];
}
static int rd(void *ctx,enum bcm_space s,unsigned r,uint32_t *v){
    struct model *p=ctx;*v=*reg(p,s,r);
    if(s==BCM_MMIO&&r==0x2448){
        if(p->jumbo_bit0_clear)*v&=~1u;
        if(p->jumbo_fault&&p->jumbo_writes)*v=p->jumbo_value;
    }
    if(s==BCM_MMIO&&(r==0x2d00||r==0x2d04)){
        unsigned bit=r==0x2d00?1u:2u;
        if(p->replenish_zero&bit)*v=0;
        if(p->replenish_invalid&bit)*v=3;
        if(p->replenish_unreadable&bit)*v=UINT32_MAX;
    }
    if(s==BCM_MMIO&&r==0x438&&p->seed_writes){
        p->seed_reads++;
        if(p->seed_override)*v=p->seed_reads==1?p->seed_initial:p->seed_final;
        if(p->seed_read_fail==p->seed_reads){
            p->last_reg=r;p->last_value=UINT32_MAX;return 0;
        }
        if(p->seed_lose_guard==p->seed_reads)p->stop_after=p->writes;
    }
    if(s==BCM_MMIO&&r==p->stats_reg&&p->stats_override)
        *v=++p->stats_reads==1?p->stats_initial:p->stats_final;
    if(s==BCM_MMIO&&r==0x1800)*v|=p->sbd_extra;
    if(s==BCM_MMIO&&p->live&&p->lag_reg==r){
        if(++p->lag_reads<=p->lag_count)*v&=~2u;
        *v|=p->lag_extra;
    }
    if(s==BCM_MMIO&&p->live&&p->rx_fault_reg==r)*v=p->rx_fault_value;
    if(s==BCM_MMIO&&r==0x3c04)*v=p->live?p->hc_live_status:p->hc_pre_status;
    if(s==BCM_MMIO&&r==0x4c00){
        if(p->wdma_unreadable&&p->live)*v=UINT32_MAX;
        else if(p->live)*v=(*v|p->wdma_extra)&~p->wdma_drop;
        else if(p->wdma_stops_exact&&!(*v&2u))*v=0x20a00000u;
        else *v|=p->wdma_extra;
    }
    if(s==BCM_MMIO&&r==0x4c04&&p->live)*v=p->wdma_status;
    if(s==BCM_MMIO&&(r==0x4434||r==0x4438)){
        unsigned bit=r==0x4434?1u:2u;
        if(p->watermark_zero&bit)*v=0;
        if(p->watermark_invalid&bit)*v=3;
        if(p->watermark_unreadable&bit)*v=UINT32_MAX;
    }
    if(s==BCM_MMIO&&r==0x4400){
        p->manager_reads++;
        if(p->manager_stuck||p->manager_reads<=p->manager_delay||
           (p->manager_lost&&p->ftq_deasserted))*v&=~2u;
        *v=(*v|p->manager_extra)&~p->manager_drop;
    }
    if(s==BCM_MMIO&&r==0x4404)*v=p->manager_status;
    if(s==BCM_MMIO&&r==0x5c00&&p->ftq_deasserted){
        p->ftq_reads++;
        if(p->ftq_stuck||p->ftq_reads<=p->ftq_delay)*v=2;
    }
    p->last_reg=r;p->last_value=*v;
    return !p->offline;
}
static int wr(void *ctx,enum bcm_space s,unsigned r,uint32_t v){
    struct model *p=ctx;uint32_t *old=reg(p,s,r);
    p->writes++;p->last_reg=r;p->last_value=v;
    if(s==BCM_MMIO&&r==0x1800){
        p->sbd_last=v;assert(v==(p->live?2u:0u));
        if(!p->live&&p->sbd_stuck_stop)return 1;
    }
    if(s==BCM_MMIO&&r==0x4c00){
        p->wdma_last=v;
        if(v&2u){
            assert(p->live&&p->mmio[0x400/4]==0x00e04808u);
            assert(p->mmio[0x3c00/4]==0x102&&p->mmio[0x3000/4]==6&&p->mmio[0x2000/4]==2);
            assert(!p->mmio[0x45c/4]&&!p->mmio[0x468/4]);
            assert(v==0x200003feu);
        }else {
            assert(!p->live&&!(v&0x00a00000u));
            if(p->wdma_stuck_stop)return 1;
        }
    }
    if(s==BCM_MMIO&&r==0x4800&&(v&2u))
        assert(p->live&&(p->mmio[0x4c00/4]&2u)&&p->mmio[0x400/4]==0x00e04808u);
    if(p->offline)return 0;
    if(p->drop_write==p->writes)return 1;
    if(s==BCM_MMIO&&r==0x6800&&v==BCM_GRC_LIVE_MODE&&p->stack_drop)return 1;
    if(s==BCM_MMIO&&(r==0x4434||r==0x4438)){
        assert(!p->live&&v==(r==0x4434?5u:10u));p->watermark_writes++;
    }
    if(s==BCM_MMIO&&(r==0x2d00||r==0x2d04)){
        assert(!p->live&&v==4u&&p->mmio[0x2c18/4]==8u);
        p->replenish_writes++;
    }
    if(s==BCM_MMIO&&r==0x3c00&&!p->live&&v==0)p->hc_idle_writes++;
    if(s==BCM_MMIO&&(r==0x3c38||r==0x3c3c)){
        assert(!p->live&&p->hc_idle_writes&&p->mmio[0x3c00/4]==0);
        p->hc_status_address_writes++;
    }
    if(s==BCM_MMIO&&r==0x3c00&&!p->live&&v==0x100)
        assert(p->hc_status_address_writes==2);
    if(s==BCM_MMIO&&r==0x2448){
        assert(!p->live);p->jumbo_writes++;p->jumbo_last_write=v;
        assert(v==2u);
    }
    if(s==BCM_MMIO&&r==0x244c)p->jumbo_nic_writes++;
    if(s==BCM_MMIO&&r==0x438){
        assert(!p->live&&v<=0x3ffu);
        if(!p->seed_writes)p->seed_first=v;
        p->seed_writes++;p->seed_last=v;
        if(p->seed_write_fail)return 0;
    }
    if(s==BCM_MMIO&&r==0x504&&p->drift_reg)
        *reg(p,p->drift_space,p->drift_reg)=p->drift_value;
    if(s==BCM_MMIO&&r==0x4400)assert(!p->live&&p->watermark_writes==2&&v==0x12);
    if(s==BCM_MMIO&&r==0x5c00){
        assert(!p->live&&p->mmio[0x4400/4]==0x12&&p->manager_reads>p->manager_delay);
        if(v==UINT32_MAX)p->ftq_asserted=1;
        else {assert(v==0&&p->ftq_asserted);p->ftq_deasserted=1;}
    }
    if(p->live&&(!p->managed||r==0x26c||r==0x304||r==0x284)){
        assert(s==BCM_MMIO&&(r==0x26c||r==0x304||r==0x284));
        if(r==0x26c){assert(((v-*old)&511)>0&&((v-*old)&511)<=8);p->rx_writes++;}
        else assert(((v-*old)&(r==0x304?BCM_TX_COUNT-1:BCM_RX_COUNT-1))==1);
    }
    *old=v;return 1;
}
static int idle(void *ctx){
    struct model *p=ctx;return !p->live&&!p->offline&&(!p->stop_after||p->writes<p->stop_after);
}
static int ready(void *ctx){
    struct model *p=ctx;
    static const unsigned queues[]={0x3c00,0x3000,0x2000,0x2800,0x2c00,0x2400,0x1c00,0x1000,0xc00,0x1800,0x1400};
    if(p->managed&&p->mmio[0x6800/4]!=BCM_GRC_LIVE_MODE)return 0;
    if(p->managed)for(unsigned i=0;i<sizeof(queues)/sizeof(queues[0]);i++){
        unsigned r=queues[i];uint32_t v=p->mmio[r/4]|(r==0x1800?p->sbd_extra:0);
        if(!bcm_hw_queue_mode_live(h.chip_id,r,v)){p->last_reg=r;p->last_value=v;return 0;}
    }
    return p->live&&!p->offline&&(!p->managed||
      ((p->mmio[0x4800/4]&3u)==2&&(p->mmio[0x4c00/4]&3u)==2&&
       (p->mmio[0x468/4]&3u)==2&&(p->mmio[0x45c/4]&3u)==2));
}
static int owned(void *ctx){return !((struct model *)ctx)->offline;}
static int master(void *ctx,int on){
    struct model *p=ctx;
    if(on){
        assert(!p->live&&p->mmio[0x4400/4]==0x12&&p->mmio[0x5c00/4]==0);
        assert(p->watermark_writes==2&&p->ftq_asserted&&p->ftq_deasserted&&p->ftq_reads>p->ftq_delay);
        assert(p->mmio[0x6800/4]==BCM_GRC_LIVE_MODE);
        assert(p->mmio[0x2458/4]==0x02001800u);
        assert(p->mmio[0x3c3c/4]==base+offsetof(struct bcm_dma,status));
        assert(p->hc_idle_writes==1&&p->hc_status_address_writes==2&&p->replenish_writes==2);
        assert(p->mmio[0x2c18/4]==8&&p->mmio[0x3c00/4]==0x100);
        assert(p->sram[0x104/4]==base+offsetof(struct bcm_dma,tx));
        assert(p->mmio[0x2448/4]==2&&p->jumbo_writes==1&&!p->jumbo_nic_writes);
        assert(!p->mmio[0x2440/4]&&!p->mmio[0x2444/4]&&!p->mmio[0x274/4]);
        assert(!(p->mmio[0x4800/4]&3)&&!(p->mmio[0x4c00/4]&3));
        p->enabled++;p->enabled_at=p->writes;
    }else p->disabled++;
    p->live=on;return 1;
}
static void pause_mock(void *ctx,unsigned us){struct model *p=ctx;assert(us);p->waits++;}
static void record_failure(void *ctx){
    struct model *p=ctx;p->failure_records++;
    p->failed_reg=p->last_reg;p->failed_value=p->last_value;
}
static const struct bcm_run_io run={&m,owned,master,pause_mock,record_failure};
static int sample(void *ctx,uint32_t w[8]){
    struct model *p=ctx;memcpy(w,p->status,sizeof(p->status));return !p->offline;
}
static const struct bcm_hw_io ops={&m,rd,wr,idle,ready,sample};
static void reset(void){
    memset(&h,0,sizeof(h));memset(&m,0,sizeof(m));
    m.mmio[0x6800/4]=0x20034;
    /* Stale classifier enables and hash bits must not survive start. */
    for(unsigned i=0;i<4;i++)m.mmio[(0x470+4*i)/4]=UINT32_MAX;
    for(unsigned i=0;i<8;i++)if(i!=2&&i!=3)m.mmio[(0x480+8*i)/4]=0x80000000;
    /* Poison unused queues and mailboxes to catch reliance on zero reset values. */
    for(unsigned i=1;i<2;i++)m.sram[(0x100+16*i+8)/4]=0x12340000;
    for(unsigned i=1;i<4;i++){m.sram[(0x200+16*i+8)/4]=0x12340000;m.mmio[(0x284+8*i)/4]=7;}
}
static void stage(void){
    reset();assert(bcm_hw_stage(&h,&ops,&dma,base,0x57785000u));assert(h.state==BCM_HW_STAGED);
    assert(m.mmio[0x2450/4]==0&&m.mmio[0x2454/4]==base+offsetof(struct bcm_dma,rx));
    assert(m.mmio[0x2458/4]==BCM_STD_RCB_FLAGS&&m.mmio[0x245c/4]==0x6000);
    assert(m.mmio[0x2448/4]==2);
    assert(!m.mmio[0x2440/4]&&!m.mmio[0x2444/4]&&!m.mmio[0x244c/4]&&!m.mmio[0x274/4]&&!m.mmio[0x30c/4]);
    assert(m.sram[0x104/4]==base+offsetof(struct bcm_dma,tx)&&m.sram[0x108/4]==BCM_TX_COUNT<<16);
    assert(m.sram[0x10c/4]==0x4000);
    assert(m.sram[0x204/4]==base+offsetof(struct bcm_dma,ret)&&m.sram[0x208/4]==512u<<16);
    assert(m.sram[0x20c/4]==0);
    assert(m.sram[0x118/4]==2&&m.sram[0x11c/4]==0);
    for(unsigned i=1;i<4;i++){
        assert(m.sram[(0x200+16*i+4)/4]==0);
        assert(m.sram[(0x200+16*i+8)/4]==((512u<<16)|2));
        assert(m.sram[(0x200+16*i+12)/4]==0&&!m.mmio[(0x284+8*i)/4]);
    }
    assert(m.mmio[0x2c18/4]==8&&m.mmio[0x2d00/4]==4);
    assert(m.mmio[0x3c08/4]==150&&m.mmio[0x3c14/4]==8);
    assert(m.mmio[0x3c00/4]==0x100&&m.mmio[0x3c38/4]==0);
    assert(m.mmio[0x3c3c/4]==base+offsetof(struct bcm_dma,status));
    assert(!m.mmio[0x26c/4]&&!m.mmio[0x304/4]&&!m.mmio[0x284/4]);
}
static void activate(void){
    stage();m.live=1;assert(bcm_hw_attach(&h,mac,&link));
    assert(h.state==BCM_HW_LIVE&&m.rx_writes==64&&m.mmio[0x26c/4]==511);
}
static void reconnect_policy(void){
    assert(bcm_reconnect_permitted(1,1,1,1,1,0));
    assert(bcm_reconnect_permitted(1,1,1,1,1,1));
    assert(!bcm_reconnect_permitted(1,1,1,1,1,2));
    for(unsigned mask=0;mask<31;mask++)
        assert(!bcm_reconnect_permitted(mask&1,mask&2,mask&4,mask&8,mask&16,0));
}
int main(void){
    reconnect_policy();
    uint8_t frame[64]={0},out[64];
    reset();assert(!bcm_hw_stage(&h,&ops,&dma,base,0x57780000u)&&!m.writes);
    stage();assert(!bcm_hw_attach(&h,mac,&link)&&h.state==BCM_HW_FAULT);
    reset();m.mmio[0x1800/4]=2;assert(!bcm_hw_stage(&h,&ops,&dma,base,0x57785100u)&&!m.writes);
    reset();m.mmio[0x2400/4]=UINT32_MAX;assert(!bcm_hw_stage(&h,&ops,&dma,base,0x57785100u)&&!m.writes);
    reset();unsigned fault_reg;uint32_t observed;
    m.mmio[0x2000/4]=1;assert(!bcm_dma_queues_idle(&m,idle,rd,&fault_reg,&observed)&&fault_reg==0x2000&&observed==1&&!m.writes);
    reset();assert(bcm_dma_queues_idle(&m,idle,rd,&fault_reg,&observed)&&!m.writes);
    reset();m.live=1;assert(!bcm_hw_stage(&h,&ops,&dma,base,0x57785000u)&&!m.writes);
    reset();m.mmio[0x6800/4]=0;assert(!bcm_hw_stage(&h,&ops,&dma,base,0x57785000u)&&!m.writes);
    reset();m.mmio[0x3c00/4]=2;assert(!bcm_hw_stage(&h,&ops,&dma,base,0x57785000u)&&!m.writes);
    reset();assert(!bcm_hw_stage(&h,&ops,&dma,0xfffff000,0x57785000u)&&!m.writes);
    reset();m.stop_after=4;assert(!bcm_hw_stage(&h,&ops,&dma,base,0x57785000u)&&m.writes==4);
    reset();m.sram[0x108/4]=1;m.drop_write=1;assert(!bcm_hw_stage(&h,&ops,&dma,base,0x57785000u)&&m.writes==1);
    assert(!bcm_hw_stage(&h,&ops,&dma,base,0x57785000u));
    stage();m.live=1;m.status[2]=1u<<16;assert(!bcm_hw_attach(&h,mac,&link));
    activate();
    for(unsigned i=0;i<1100;i++){
        unsigned slot=i&511,id=dma.rx[slot].index_len>>16;
        frame[0]=(uint8_t)i;memcpy(dma.rx_buf[id],frame,sizeof(frame));
        dma.ret[slot]=dma.rx[slot];dma.ret[slot].index_len=(id<<16)|64;
        dma.ret[slot].type_flags=4;
        unsigned next=(slot+1)&511;
        m.status[2]=next<<16;
        m.status[4]=(m.status[4]&0xffff0000u)|next;
        assert(link.recv(link.context,out,sizeof(out))==60&&!memcmp(out,frame,60));
        assert(m.mmio[0x284/4]==next&&m.mmio[0x26c/4]==(slot&511));
        assert(!link.send(link.context,frame,60));
        assert(m.mmio[0x304/4]==((i+1)&(BCM_TX_COUNT-1)));
        m.status[4]=(m.status[4]&65535u)|(((i+1)&(BCM_TX_COUNT-1))<<16);
    }
    assert(m.rx_writes==1164);
    m.status[0]=4;assert(link.send(link.context,frame,60)<0&&h.state==BCM_HW_FAULT);
    activate();m.drop_write=m.writes+1;
    assert(link.send(link.context,frame,60)<0&&h.state==BCM_HW_FAULT);
    unsigned count=m.writes;assert(link.send(link.context,frame,60)<0&&m.writes==count);
    activate();m.live=0;assert(link.send(link.context,frame,60)<0&&h.state==BCM_HW_FAULT);
    activate();bcm_hw_quarantine(&h);assert(link.send(link.context,frame,60)<0);
    /* Full ordered start/stop: BME never asserted before all RCBs and
     * status base are staged. TX/RX exercise the same live callbacks. */
    reset();m.managed=1;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.enabled==1&&m.live&&m.mmio[0x4900/4]==4&&m.mmio[0x3668/4]==0x40000);
    assert(m.mmio[0x6800/4]==BCM_GRC_LIVE_MODE);
    for(unsigned i=0;i<4;i++)assert(!m.mmio[(0x470+4*i)/4]);
    for(unsigned i=0;i<8;i++)if(i!=2&&i!=3)assert(!m.mmio[(0x480+8*i)/4]);
    struct bcm_mac_counters counters;
    m.mmio[0x874/4]=4;m.mmio[0x224c/4]=7;m.mmio[0x898/4]=UINT32_MAX;
    bcm_hw_mac_counters(&h,&counters);
    assert(counters.value[BCM_MAC_TX_BCAST]==4&&counters.value[BCM_MAC_RX_NO_BD]==7);
    assert(counters.valid==((1u<<BCM_MAC_COUNTER_COUNT)-1u-(1u<<BCM_MAC_RX_FCS)));

    assert(!link.send(link.context,frame,60));
    m.status[4]=1u<<16;
    dma.ret[0]=dma.rx[0];dma.ret[0].index_len=64;dma.ret[0].type_flags=4;
    memcpy(dma.rx_buf[0],frame,64);m.status[2]=1u<<16;m.status[4]|=1;
    assert(link.recv(link.context,out,sizeof(out))==60&&h.rings.tx_cons==1);
    assert(bcm_hw_stop(&h,&run)&&!m.live&&m.disabled>=1&&h.state==BCM_HW_FAULT);
    assert(m.mmio[0x6800/4]==BCM_GRC_DMA_MODE);
    bcm_hw_mac_counters(&h,&counters);assert(!counters.valid);
    assert(!(m.mmio[0x4800/4]&2)&&!(m.mmio[0x4c00/4]&2)&&link.send(link.context,frame,60)<0);
    unsigned first_live_write=m.enabled_at+1;
    reset();m.managed=1;m.stack_drop=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(!m.enabled&&!m.rx_writes&&m.failed_reg==0x6800&&m.failed_value==BCM_GRC_DMA_MODE);
    assert(!strcmp(h.phase,"HOST STACK READY"));
    reset();m.managed=1;m.drop_write=first_live_write;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.enabled==1&&m.disabled>=1&&!m.live&&h.state==BCM_HW_FAULT);
    reset();m.managed=1;m.mmio[0x1800/4]=2;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link)&&!m.enabled&&!m.writes);
    reset();m.managed=1;m.drop_write=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link)&&!m.enabled&&!m.live);
    reset();m.managed=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,0,&link)&&!m.enabled&&!m.writes);
    /* Build 58 physical rollback word: 0x20a00000. Accept it only
     * as a disabled readback, never as proof of successful engine start. */
    reset();m.managed=1;m.wdma_extra=0x00a00000u;m.wdma_stops_exact=1;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    uint32_t v;
    assert(rd(&m,BCM_MMIO,0x4c00,&v)&&v==0x20a003feu);
    assert(bcm_hw_stop(&h,&run)&&!m.live);
    assert(rd(&m,BCM_MMIO,0x4c00,&v)&&v==0x20a00000u&&!(m.wdma_last&0x00a00000u));
    reset();m.managed=1;m.wdma_extra=0x00a00000u;m.wdma_drop=0x3feu;m.wdma_stops_exact=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.failure_records==1&&m.failed_reg==0x4c00&&m.failed_value==0x20a00000u);
    assert(!strcmp(h.phase,"WRITE DMA MODE AND STATUS")&&!m.live&&h.state==BCM_HW_FAULT);
    assert(!m.mmio[0x4800/4]&&!m.mmio[0x26c/4]);
    /* A different original failure must survive the exact rollback word. */
    reset();m.managed=1;m.wdma_extra=0x00a00000u;m.wdma_stops_exact=1;m.drop_write=first_live_write;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.failure_records==1&&m.failed_reg==0x3c00&&m.last_reg==0x4c00&&m.last_value==0x20a00000u&&!m.live);
    reset();m.managed=1;m.wdma_status=4;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.failed_reg==0x4c04&&m.failed_value==4&&!m.live);
    reset();m.managed=1;m.wdma_unreadable=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.failed_reg==0x4c00&&m.failed_value==UINT32_MAX&&!m.live);
    reset();m.managed=1;m.wdma_extra=1u;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link)&&!m.live);
    reset();m.managed=1;m.wdma_drop=4u;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link)&&!m.live);
    reset();m.managed=1;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    m.wdma_stuck_stop=1;
    assert(!bcm_hw_stop(&h,&run)&&!m.live&&h.state==BCM_HW_FAULT);
    /* Hardware fixture: physical B0 0x4434 returns zero after write 5.
     * Companion 0x4438 may echo 10 or zero; both are narrowly scoped
     * exceptions, with operational BMAN and FTQ gates before BME. */
    reset();m.managed=1;m.watermark_zero=1;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.watermark_writes==2&&m.enabled==1&&m.live);
    assert(bcm_hw_stop(&h,&run)&&!m.live);
    reset();m.managed=1;m.watermark_zero=3;m.manager_delay=3;m.ftq_delay=4;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.manager_reads>=5&&m.ftq_reads>=6&&m.enabled==1);
    assert(bcm_hw_stop(&h,&run));
    reset();m.managed=1;m.watermark_zero=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785000,mac,1000,1,&link));
    assert(!m.enabled&&m.failed_reg==0x4434&&m.failed_value==0);
    for(unsigned bit=1;bit<=2;bit++){
        reset();m.managed=1;m.watermark_invalid=bit;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(!m.enabled&&m.failed_reg==(bit==1?0x4434u:0x4438u)&&m.failed_value==3);
        reset();m.managed=1;m.watermark_unreadable=bit;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(!m.enabled&&m.failed_value==UINT32_MAX);
    }
    reset();m.managed=1;m.watermark_zero=3;m.manager_stuck=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.manager_reads==200&&!m.enabled&&m.failed_reg==0x4400);
    reset();m.managed=1;m.watermark_zero=3;m.manager_status=4;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(!m.enabled&&m.failed_reg==0x4404&&m.failed_value==4);
    reset();m.managed=1;m.watermark_zero=3;m.manager_extra=8;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(!m.enabled&&m.failed_reg==0x4400);
    reset();m.managed=1;m.watermark_zero=3;m.ftq_stuck=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.ftq_reads==200&&!m.enabled&&m.failed_reg==0x5c00&&m.failed_value==2);
    reset();m.managed=1;m.watermark_zero=3;m.manager_lost=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(!m.enabled&&m.failed_reg==0x4400);
    reset();m.mmio[0x3c00/4]=0x1800;m.mmio[0x2448/4]=0x12340000;
    assert(bcm_hw_stage(&h,&ops,&dma,base,0x57785100));
    assert(m.mmio[0x3c00/4]==0x100&&m.mmio[0x2448/4]==2);
    /* Exact physical B0 fixture: legacy write 3 would read back 2.
     * The disabled-only write must now be 2, not merely ignore bit 0.
     * A reset-fixed NIC-local address is not an active DMA target. */
    reset();m.managed=1;m.jumbo_bit0_clear=1;m.mmio[0x244c/4]=0x7000;
    m.mmio[0x2440/4]=1;m.mmio[0x2444/4]=0xdead0000;m.mmio[0x274/4]=7;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.jumbo_last_write==2&&m.jumbo_writes==1&&!m.jumbo_nic_writes);
    assert(m.mmio[0x2448/4]==2&&m.mmio[0x244c/4]==0x7000&&!m.mmio[0x2440/4]&&!m.mmio[0x2444/4]);
    assert(bcm_hw_stop(&h,&run)&&!m.live);
    const uint32_t invalid_jumbo[]={0,1,3,UINT32_MAX,0x20000002u};
    for(unsigned i=0;i<sizeof(invalid_jumbo)/sizeof(invalid_jumbo[0]);i++){
        reset();m.managed=1;m.jumbo_fault=1;m.jumbo_value=invalid_jumbo[i];
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(!m.enabled&&m.failed_reg==0x2448&&m.failed_value==invalid_jumbo[i]);
        assert(!strcmp(h.phase,"JUMBO RING DISABLE"));
    }
    /* Build 61 physical B0: standard replenishment low-watermark
     * 0x2d00 returned zero after write 4. Do not skip the write or
     * confuse it with HC_MODE. Both 0/4 are allowed only on these
     * two non-address B0 fields; all active controls remain exact. */
    for(unsigned zero=1;zero<=3;zero++){
        reset();m.managed=1;m.replenish_zero=zero;
        assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(m.replenish_writes==2&&m.enabled==1&&m.live);
        uint32_t actual;
        assert(rd(&m,BCM_MMIO,0x2d00,&actual)&&actual==((zero&1)?0u:4u));
        assert(rd(&m,BCM_MMIO,0x2d04,&actual)&&actual==((zero&2)?0u:4u));
        assert(bcm_hw_stop(&h,&run)&&!m.live);
    }
    for(unsigned bit=1;bit<=2;bit++){
        unsigned target=bit==1?0x2d00u:0x2d04u;
        reset();m.managed=1;m.replenish_zero=bit;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785000,mac,1000,1,&link));
        assert(!m.enabled&&!m.live&&m.failed_reg==target&&m.failed_value==0);
        assert(!strcmp(h.phase,"RX REPLENISH THRESHOLDS"));
        reset();m.managed=1;m.replenish_invalid=bit;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(!m.enabled&&!m.live&&m.failed_reg==target&&m.failed_value==3);
        reset();m.managed=1;m.replenish_unreadable=bit;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(!m.enabled&&!m.live&&m.failed_reg==target&&m.failed_value==UINT32_MAX);
    }
    /* Physical builds 62 and 63 observed 0x003f and 0x03bc,
     * respectively. Synthetic MAC requests 0x1b0. No fixed retry
     * and no stable seed assumption: both legal observations are
     * accepted, while the original write is still required. */
    const uint8_t seedmac[6]={2,0x12,0x34,0x56,0x78,0x9a};
    reset();m.managed=1;m.seed_override=1;m.seed_initial=0x3f;m.seed_final=0x3bc;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,seedmac,1000,1,&link));
    assert(m.seed_first==0x1b0&&m.seed_last==0x1b0&&m.seed_writes==1&&m.seed_reads==2&&m.enabled==1);
    assert(bcm_hw_stop(&h,&run)&&!m.live);
    /* Every legal ten-bit value at both verification points on
     * both supported revisions, with a changing value each time. */
    for(unsigned rev=0;rev<=1;rev++){
        uint32_t chip=0x57785000u|(rev<<8);
        for(unsigned value=0;value<=0x3ff;value++){
            reset();m.managed=1;m.seed_override=1;
            m.seed_initial=value;m.seed_final=value^0x3ffu;
            assert(bcm_hw_start(&h,&ops,&run,&dma,base,chip,seedmac,1000,1,&link));
            assert(m.seed_writes==1&&m.seed_first==0x1b0&&m.seed_reads==2&&m.enabled==1);
            assert(bcm_hw_stop(&h,&run)&&!m.live);
        }
    }
    const uint32_t invalid_seed[]={0x400,0x13ff,0x80000000u,UINT32_MAX};
    for(unsigned i=0;i<sizeof(invalid_seed)/sizeof(invalid_seed[0]);i++){
        for(unsigned final=0;final<=1;final++){
            reset();m.managed=1;m.seed_override=1;
            m.seed_initial=final?0x3f:invalid_seed[i];m.seed_final=final?invalid_seed[i]:0x3bc;
            assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,seedmac,1000,1,&link));
            assert(m.seed_writes==1&&!m.enabled&&!m.live&&m.failed_reg==0x438&&m.failed_value==invalid_seed[i]);
            assert(!strcmp(h.phase,final?"MAC CONFIG FINAL VERIFICATION":"MAC BACKOFF SEED"));
        }
    }
    for(unsigned read=1;read<=2;read++){
        reset();m.managed=1;m.seed_read_fail=read;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,seedmac,1000,1,&link));
        assert(!m.enabled&&!m.live&&m.failed_reg==0x438&&m.failed_value==UINT32_MAX);
        reset();m.managed=1;m.seed_lose_guard=read;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,seedmac,1000,1,&link));
        assert(!m.enabled&&!m.live&&m.failed_reg==0x438);
    }
    reset();m.managed=1;m.seed_write_fail=1;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,seedmac,1000,1,&link));
    assert(!m.enabled&&!m.live&&m.seed_writes==1&&m.seed_reads==0&&m.failed_reg==0x438);
    /* Optional statistics selection may implement only a subset
     * of requested counter bits. Still reject unexpected bits and
     * unreadable registers, including the RX DACK_FIX bit. */
    const unsigned stat_regs[]={0x2018,0xc0c};
    const uint32_t stat_bad[]={0x40000,0x800000,UINT32_MAX};
    for(unsigned i=0;i<sizeof(stat_regs)/sizeof(stat_regs[0]);i++){
        reset();m.managed=1;m.stats_reg=stat_regs[i];m.stats_override=1;
        m.stats_initial=0;m.stats_final=0x00100001;
        assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(m.stats_reads==2&&m.mmio[stat_regs[i]/4]==0x007bffff&&m.enabled==1);
        assert(bcm_hw_stop(&h,&run));
        for(unsigned j=0;j<sizeof(stat_bad)/sizeof(stat_bad[0]);j++){
            for(unsigned final=0;final<=1;final++){
                reset();m.managed=1;m.stats_reg=stat_regs[i];m.stats_override=1;
                m.stats_initial=final?0x1:stat_bad[j];m.stats_final=final?stat_bad[j]:0;
                assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
                assert(!m.enabled&&!m.live&&m.failed_reg==stat_regs[i]&&m.failed_value==stat_bad[j]);
                assert(!strcmp(h.phase,final?"MAC CONFIG FINAL VERIFICATION":"MAC MTU AND CLASSIFIER"));
            }
        }
    }
    /* A stale address or flags after a successful stage must still
     * prevent mastering, not merely rely on earlier immediate checks. */
    static const struct {enum bcm_space s;unsigned r;uint32_t v;} drift[]={
        {BCM_MMIO,0x2448,0},{BCM_MMIO,0x2444,0x1000},{BCM_MMIO,0x274,1},
        {BCM_MMIO,0x2450,1},{BCM_MMIO,0x2454,0x123000},
        {BCM_MMIO,0x2458,0},{BCM_SRAM,0x104,0x1000},{BCM_SRAM,0x118,0},
        {BCM_SRAM,0x204,0x3000},{BCM_SRAM,0x218,0},
        {BCM_MMIO,0x30c,1},{BCM_MMIO,0x294,1},
        {BCM_MMIO,0x3c00,0x80},{BCM_MMIO,0x3c38,1},{BCM_MMIO,0x3c3c,0},
        {BCM_MMIO,0x26c,1},{BCM_MMIO,0x2c18,0},{BCM_MMIO,0x2d00,3},
        {BCM_MMIO,0x2d04,3},{BCM_MMIO,0x3c08,0},{BCM_MMIO,0x3c0c,0},
        {BCM_MMIO,0x3c10,0},{BCM_MMIO,0x3c14,0},{BCM_MMIO,0x3c20,1},
        {BCM_MMIO,0x3c24,1}
    };
    for(unsigned i=0;i<sizeof(drift)/sizeof(drift[0]);i++){
        reset();m.managed=1;m.drift_space=drift[i].s;m.drift_reg=drift[i].r;m.drift_value=drift[i].v;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(!m.enabled&&!m.live&&m.failed_reg==drift[i].r&&m.failed_value==drift[i].v);
        assert(!strcmp(h.phase,"RCB AND STATUS FINAL VERIFICATION"));
    }
    static const struct {unsigned r;uint32_t v;} mac_drift[]={
        {0x410,0},{0x414,0},{0x438,0x400},{0x43c,0},{0x464,0},
        {0x470,1},{0x480,0x80000000},{0x500,0},{0x2010,0},{0x2018,0x40000},{0x2014,0},{0xc0c,0x800000},{0xc08,0}
    };
    for(unsigned i=0;i<sizeof(mac_drift)/sizeof(mac_drift[0]);i++){
        reset();m.managed=1;m.drift_space=BCM_MMIO;m.drift_reg=mac_drift[i].r;
        m.drift_value=mac_drift[i].v;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(!m.enabled&&!m.live&&m.failed_reg==m.drift_reg&&m.failed_value==m.drift_value);
        assert(!strcmp(h.phase,"MAC CONFIG FINAL VERIFICATION"));
    }
    /* Posted-write flush may see enable lag, but the full control
     * value must settle before continuing and before any producer. */
    reset();m.managed=1;m.lag_reg=0x3c00;m.lag_count=3;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.lag_reads==4&&m.enabled==1&&m.rx_writes);
    assert(bcm_hw_stop(&h,&run));
    reset();m.managed=1;m.lag_reg=0x3000;m.lag_count=500;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.lag_reads==201&&m.failed_reg==0x3000&&m.failed_value==4&&!m.live&&!m.rx_writes);
    reset();m.managed=1;m.lag_reg=0x2400;m.lag_extra=0x10000;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.failed_reg==0x2400&&m.failed_value==0x10002&&!m.live&&!m.rx_writes);
    /* Exact Build 64 B0 0x1800=0x12; preserve single-queue writes,
     * allow 0x10 only at that address/revision, including disabled stop. */
    reset();m.managed=1;m.sbd_extra=0x10;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.sbd_last==2&&m.rx_writes==64&&m.live);
    assert(!link.send(link.context,frame,60));
    assert(bcm_hw_stop(&h,&run)&&!m.live&&m.sbd_last==0);
    reset();m.managed=1;m.sbd_extra=0x10;m.lag_reg=0x1800;m.lag_count=3;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.lag_reads==4&&bcm_hw_stop(&h,&run));
    reset();m.managed=1;m.sbd_extra=0x10;m.lag_reg=0x1800;m.lag_count=500;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.failed_reg==0x1800&&m.failed_value==0x10&&!m.live&&!m.rx_writes);
    reset();m.managed=1;m.sbd_extra=0x10;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785000,mac,1000,1,&link));
    assert(m.failed_reg==0x1800&&m.failed_value==0x12&&!m.live&&!m.rx_writes);
    const uint32_t invalid_sbd[]={1,4,0x20,0x40,UINT32_MAX};
    for(unsigned i=0;i<sizeof(invalid_sbd)/sizeof(invalid_sbd[0]);i++){
        reset();m.managed=1;m.sbd_extra=0x10;m.lag_reg=0x1800;m.lag_extra=invalid_sbd[i];
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(m.failed_reg==0x1800&&m.failed_value==(0x12|invalid_sbd[i])&&!m.live&&!m.rx_writes);
    }
    static const struct {unsigned r;uint32_t v;} queue_cases[]={
        {0x3c00,0x102},{0x3000,6},{0x2000,2},{0x2800,2},{0x2c00,2},
        {0x2400,2},{0x1c00,2},{0x1000,2},{0xc00,2},{0x1800,2},{0x1400,2}
    };
    for(unsigned i=0;i<sizeof(queue_cases)/sizeof(queue_cases[0]);i++){
        unsigned r=queue_cases[i].r;uint32_t v=queue_cases[i].v;
        assert(bcm_hw_queue_mode_live(0x57785100,r,v));
        for(unsigned bit=0;bit<32;bit++){
            uint32_t changed=v^(UINT32_C(1)<<bit);
            assert(bcm_hw_queue_mode_live(0x57785100,r,changed)==(r==0x1800&&bit==4));
            assert(!bcm_hw_queue_mode_live(0x57785000,r,changed));
        }
        if(r!=0x1800){
            reset();m.managed=1;m.lag_reg=r;m.lag_extra=0x10;
            assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
            assert(m.failed_reg==r&&m.failed_value==(v|0x10)&&!m.rx_writes&&!m.live);
        }
    }
    reset();m.managed=1;m.sbd_extra=0x10;m.rx_fault_reg=0x1804;m.rx_fault_value=4;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.failed_reg==0x1804&&m.failed_value==4&&!m.live&&!m.rx_writes);
    reset();m.managed=1;m.sbd_extra=0x10;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    m.sbd_extra=0x30;assert(link.send(link.context,frame,60)<0&&h.state==BCM_HW_FAULT);
    assert(m.last_reg==0x1800&&m.last_value==0x32);
    m.sbd_extra=0x10;assert(bcm_hw_stop(&h,&run)&&!m.live);
    reset();m.managed=1;m.sbd_extra=0x10;
    assert(bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    m.sbd_stuck_stop=1;assert(!bcm_hw_stop(&h,&run)&&!m.live&&m.sbd_last==0);
    reset();m.managed=1;m.hc_pre_status=4;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(!m.enabled&&m.failed_reg==0x3c04&&m.failed_value==4);
    reset();m.managed=1;m.hc_live_status=4;
    assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
    assert(m.enabled==1&&!m.live&&m.failed_reg==0x3c04&&m.failed_value==4);
    const unsigned queue_faults[]={0x2c04,0x2404,0x3004};
    for(unsigned i=0;i<sizeof(queue_faults)/sizeof(queue_faults[0]);i++){
        reset();m.managed=1;m.rx_fault_reg=queue_faults[i];
        m.rx_fault_value=i==1?0x10u:4u;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(m.enabled==1&&!m.live&&m.failed_reg==m.rx_fault_reg&&m.failed_value==m.rx_fault_value);
        assert(!strcmp(h.phase,"RX QUEUE STATUS")&&!m.rx_writes);
    }
    const unsigned tx_faults[]={0x1404,0x1804,0x2004};
    for(unsigned i=0;i<sizeof(tx_faults)/sizeof(tx_faults[0]);i++){
        reset();m.managed=1;m.rx_fault_reg=tx_faults[i];m.rx_fault_value=i==2?8u:4u;
        assert(!bcm_hw_start(&h,&ops,&run,&dma,base,0x57785100,mac,1000,1,&link));
        assert(m.enabled==1&&!m.live&&m.failed_reg==m.rx_fault_reg&&m.failed_value==m.rx_fault_value);
        assert(!strcmp(h.phase,"TX AND CLASSIFIER QUEUE STATUS")&&!m.rx_writes);
    }
    puts("PASS: BCM57785 RCB programming, status base, quiescence gates, mailbox strides/wrap, readback and DMA status fault quarantine (register model)");
}

