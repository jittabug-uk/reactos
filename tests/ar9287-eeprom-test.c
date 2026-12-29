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
int main(void){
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
