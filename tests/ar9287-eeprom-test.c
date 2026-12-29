#include "ar9287-eeprom.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct model {
    uint16_t words[128+AR9287_ROM_WORDS];
    unsigned reads,commands,delays,addr,polls,lose_after;
    uint32_t srev,status;
    int owned,timeout,swapped;
};
static struct model m;static struct ar9287_rom rom;
static uint16_t swap(uint16_t v){return (uint16_t)((v<<8)|(v>>8));}
static int safe(void *x){struct model *p=x;return p->owned&&(!p->lose_after||p->reads<p->lose_after);}
static int rd(void *x,unsigned reg,uint32_t *v){
    struct model *p=x;assert(safe(p));p->reads++;
    if(reg==0x4020){*v=p->srev;return 1;}
    if(reg==0x407c){
        *v=p->status|(p->timeout||p->polls++<2?0x10000u:p->words[p->addr]);return 1;
    }
    assert(reg>=0x2000&&!(reg&3));
    p->addr=(reg-0x2000)/4;
    assert(p->addr<128+AR9287_ROM_WORDS);
    p->commands++;p->polls=0;*v=UINT32_MAX;return 1;
}
static void delay(void *x,unsigned us){struct model *p=x;assert(us==10);p->delays++;}
static const struct ar9287_rom_io io={&m,rd,delay,safe};
static void seed(int swapped){
    memset(&m,0,sizeof(m));memset(&rom,0,sizeof(rom));m.owned=1;m.srev=0x1800ff;
    m.words[0]=swapped?0x5aa5:0xa55a;
    uint16_t *w=m.words+128;
    w[0]=726;w[2]=0xe003;w[4]=0x30;w[5]=0x31;
    w[6]=0x1102;w[7]=0x3322;w[8]=0x5544;w[9]=0x0303;
    /* Numeric fields have native order, byte arrays follow EEPROM bus order. */
    if(swapped){for(unsigned i=6;i<=9;i++)w[i]=swap(w[i]);}
    uint16_t sum=0;for(unsigned i=0;i<AR9287_ROM_WORDS;i++)sum^=w[i];w[1]=(uint16_t)~sum;
}
struct handoff_model {
    uint16_t cmd;
    unsigned writes,waits,reads;
    enum ar9287_gate gate;
    int pending,after_pending,fail_clear,ignore_clear,fail_wait,changed;
};
static enum ar9287_gate h_idle(void *ctx){return ((struct handoff_model *)ctx)->gate;}
static int h_command(void *ctx,uint16_t *out){
    struct handoff_model *m=ctx;
    *out=m->cmd;
    return 1;
}
static int h_clear(void *ctx,uint16_t expected){
    struct handoff_model *m=ctx;
    assert(m->gate==AR_GATE_OK&&expected==m->cmd&&(expected&4u));
    assert(m->reads>=2&&m->waits>=1);
    m->writes++;
    if(m->fail_clear)return 0;
    if(!m->ignore_clear)m->cmd&=(uint16_t)~4u;
    return 1;
}
static int h_pending(void *ctx){
    struct handoff_model *m=ctx;
    m->reads++;
    int pending=m->writes?m->after_pending:m->pending;
    if(pending==2)return m->reads<3;
    return pending;
}
static int h_wait(void *ctx){
    struct handoff_model *m=ctx;
    m->waits++;
    if(m->changed)m->cmd^=0x100u;
    return !m->fail_wait;
}
static void handoff_tests(void){
    struct handoff_model m;
    const struct ar9287_handoff_io io={&m,h_idle,h_command,h_clear,h_pending,h_wait};
    int off=0;
    m=(struct handoff_model){.cmd=0x407};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_OK&&off&&m.cmd==0x403&&m.writes==1&&m.reads==4);
    m=(struct handoff_model){.cmd=0x403};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_OK&&!off&&!m.writes);
    m=(struct handoff_model){.cmd=0x407,.gate=AR_GATE_ACTIVE};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_ACTIVE&&!off&&!m.writes);
    m=(struct handoff_model){.cmd=0x407,.gate=AR_GATE_ASLEEP};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_ASLEEP&&!off&&!m.writes);
    m=(struct handoff_model){.cmd=0x407,.pending=-1};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_PCIE&&!off&&!m.writes);
    m=(struct handoff_model){.cmd=0x407,.pending=1};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_DRAIN&&!off&&!m.writes&&m.reads==25);
    m=(struct handoff_model){.cmd=0x407,.pending=2};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_OK&&off&&m.writes==1&&m.reads==6);
    m=(struct handoff_model){.cmd=0x407,.after_pending=1};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_DRAIN&&off&&m.writes==1&&m.cmd==0x403);
    m=(struct handoff_model){.cmd=0x407,.after_pending=-1};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_PCIE&&off&&m.writes==1);
    m=(struct handoff_model){.cmd=0x407,.fail_clear=1};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_DMA_DISABLE&&!off&&m.writes==1);
    m=(struct handoff_model){.cmd=0x407,.ignore_clear=1};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_DMA_DISABLE&&!off&&m.writes==1);
    m=(struct handoff_model){.cmd=0x407,.changed=1};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_PCI&&!off&&!m.writes);
    m=(struct handoff_model){.cmd=0x407,.fail_wait=1};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_TIMEOUT&&!off&&!m.writes);
    m=(struct handoff_model){.cmd=0xffff};
    assert(ar9287_dma_handoff(&io,&off)==AR_GATE_PCI&&!off&&!m.writes);
    assert(ar9287_idle_gate(6,2,0,0,0,0)==AR_GATE_OK);
    assert(ar9287_idle_gate(6,2,0,0,0,1)==AR_GATE_ACTIVE);
    puts("PASS: AR9287 idle-only bus master handoff, stable PCIe drain, refusal and readback fault cases");
}
/* Model the reset register order, ownership loss and timeout paths. */
struct wake_model {
    uint32_t rtc,rc,cause,srev;
    unsigned writes,waits,fail_at,lose_at;
    int stuck_rtc,stuck_rc,fail_wait;
};
static const unsigned wake_regs[]={0x704c,0x4000,0x7040,0x4000,0x7040,0x704c,0x4000,0x7000,0x7000,0x4000,0x7014,0x7048,0x704c};
static const uint32_t wake_vals[]={3,1,0,0,1,3,1,1,0,0,0x142c,2,3};
static int w_safe(void *ctx){
    struct wake_model *m=ctx;return !m->lose_at||m->writes<m->lose_at;
}
static int w_read(void *ctx,unsigned off,uint32_t *v){
    struct wake_model *m=ctx;assert(w_safe(m));
    switch(off){
    case 0x4020:*v=m->srev;break;
    case 0x7044:*v=m->rtc;break;
    case 0x4028:*v=m->cause;break;
    case 0x7000:*v=m->rc;break;
    default:assert(0);
    }
    return 1;
}
static int w_write(void *ctx,unsigned off,uint32_t v){
    struct wake_model *m=ctx;assert(w_safe(m));
    unsigned i=m->writes++;
    assert(i<sizeof(wake_regs)/sizeof(*wake_regs)&&wake_regs[i]==off&&wake_vals[i]==v);
    if(m->fail_at==m->writes)return 0;
    if(off==0x7040&&v&&!m->stuck_rtc)m->rtc=2;
    if(off==0x7000)m->rc=m->stuck_rc?1:v;
    return 1;
}
static int w_wait(void *ctx){struct wake_model *m=ctx;m->waits++;return !m->fail_wait;}
static void wake_tests(void){
    struct wake_model m;unsigned stage;
    const struct ar9287_wake_io o={&m,w_safe,w_read,w_write,w_wait};
    const struct wake_model seed={.srev=0x1812ff,.rtc=1};
    for(unsigned i=1;i<=8;i*=2){
        m=seed;m.rtc=i;
        assert(ar9287_rtc_known(i));
        if(i==2)assert(!ar9287_power_on(&o,&stage)&&!m.writes);
        else assert(ar9287_power_on(&o,&stage)&&stage==5&&m.writes==13&&m.rtc==2);
    }
    for(unsigned i=1;i<=13;i++){
        m=seed;m.fail_at=i;
        assert(!ar9287_power_on(&o,&stage)&&m.writes==i);
        m=seed;m.lose_at=i;
        assert(!ar9287_power_on(&o,&stage)&&m.writes==i);
    }
    m=seed;m.rtc=0;assert(!ar9287_power_on(&o,&stage)&&!m.writes);
    m=seed;m.rtc=UINT32_MAX;assert(!ar9287_power_on(&o,&stage)&&!m.writes);
    m=seed;m.srev=0;assert(!ar9287_power_on(&o,&stage)&&!m.writes);
    m=seed;m.stuck_rtc=1;assert(!ar9287_power_on(&o,&stage)&&stage==2&&m.writes==5&&m.waits==51);
    m=seed;m.cause=0x1000;assert(!ar9287_power_on(&o,&stage)&&stage==3&&m.writes==6);
    m=seed;m.stuck_rc=1;assert(!ar9287_power_on(&o,&stage)&&stage==3&&m.writes==9);
    m=seed;m.fail_wait=1;assert(!ar9287_power_on(&o,&stage)&&stage==1&&m.writes==3);
    puts("PASS: AR9287 RTC reset/wake order, ownership-loss and timeout cases");
}
int main(void){
    handoff_tests();
    wake_tests();
    uint8_t rev;
    assert(ar9287_revision(0x1812ff,&rev)&&rev==2);
    assert(ar9287_rom_gate(2,2,0,0,0,0)==AR_GATE_OK);
    assert(ar9287_rom_gate(0,2,0,0,0,0)==AR_GATE_PCI);
    assert(ar9287_rom_gate(6,2,0,0,0,0)==AR_GATE_MASTER);
    assert(ar9287_rom_gate(2,4,0,0,0,0)==AR_GATE_ASLEEP);
    assert(ar9287_rom_gate(2,2,4,0,0,0)==AR_GATE_ACTIVE);
    assert(ar9287_rom_gate(2,2,0,1,0,0)==AR_GATE_ACTIVE);
    assert(ar9287_rom_gate(2,2,0,0,1,0)==AR_GATE_ACTIVE);
    assert(ar9287_rom_gate(2,2,0,0,0,1)==AR_GATE_ACTIVE);
    assert(ar9287_rom_gate(2,2,UINT32_MAX,0,0,0)==AR_GATE_ACTIVE);
    assert(ar9287_revision(0x1800ff,&rev)&&rev==0);
    assert(ar9287_revision(0x1803ff,&rev)&&rev==3);
    assert(!ar9287_revision(0x1804ff,&rev));
    assert(!ar9287_revision(0x1800fe,&rev));
    assert(!ar9287_revision(0x1800ff|0x2000,&rev));
    assert(!ar9287_revision(0x0800ff,&rev));
    for(int swapped=0;swapped<2;swapped++){
        seed(swapped);assert(ar9287_read_rom(&rom,&io,0x002e168c));
        assert(rom.valid&&!rom.fault&&rom.version==0xe003&&rom.length==726&&rom.swapped==swapped);
        assert(rom.regulatory[0]==0x30&&rom.regulatory[1]==0x31);
        const uint8_t mac[]={2,0x11,0x22,0x33,0x44,0x55};
        assert(!memcmp(mac,rom.mac,6)&&rom.rx_mask==3&&rom.tx_mask==3);
        assert(m.commands==AR9287_ROM_WORDS+1&&m.delays==2*m.commands);
    }
    seed(0);assert(!ar9287_read_rom(&rom,&io,0x002b168c)&&!m.reads);
    seed(0);m.owned=0;assert(!ar9287_read_rom(&rom,&io,0x002e168c)&&!m.reads);
    seed(0);m.timeout=1;assert(!ar9287_read_rom(&rom,&io,0x002e168c)&&m.delays==1000&&m.commands==1);
    seed(0);m.status=0x80000;assert(!ar9287_read_rom(&rom,&io,0x002e168c)&&m.commands==1);
    seed(0);m.status=0x40000;assert(!ar9287_read_rom(&rom,&io,0x002e168c)&&m.commands==1);
    seed(0);m.words[0]=0xffff;assert(!ar9287_read_rom(&rom,&io,0x002e168c)&&m.commands==1);
    seed(0);m.words[128+300]^=1;assert(!ar9287_read_rom(&rom,&io,0x002e168c)&&!rom.valid&&rom.fault);
    seed(0);m.lose_after=15;assert(!ar9287_read_rom(&rom,&io,0x002e168c)&&m.reads==15);
    puts("PASS: AR9287 silicon revision, EEPROM read protocol, endian handling, XOR checksum, MAC/chain validation, bounded refusal (register model)");
}
