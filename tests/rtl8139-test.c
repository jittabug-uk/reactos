#include "rtl8139.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
/* Register/DMA fixture for boundary cases, not a hardware-emulation claim. */
struct fixture {
    uint32_t r[256],clock;
    uint8_t rx[RTL_RX_STORAGE], tx[RTL_TX_STORAGE];
    unsigned sends;
    int reset_stuck,tx_stuck,stop_stuck,cplus_latched,cplus_stuck;
};
static uint32_t read_reg(void *ctx,unsigned reg,unsigned width){
    struct fixture *f=ctx;(void)width;return f->r[reg];
}
static void write_reg(void *ctx,unsigned reg,unsigned width,uint32_t value){
    struct fixture *f=ctx;(void)width;
    if(reg==0x37){
        if(value==0x10){
            if(f->reset_stuck){f->r[reg]=value;return;}
            f->r[reg]=1;
            f->cplus_latched=0;f->r[0xe0]=f->cplus_stuck?1:0;
            for(unsigned i=0;i<4;i++)f->r[0x10+4*i]=0x2000;
            return;
        }
        if(value==0&&f->stop_stuck)return;
        f->r[reg]=value|1;return;
    }
    /* QEMU latches C+ mode even for a zero write. Legacy transmit then
       cannot complete; the correct initialization must never write here. */
    if(reg==0xe0){f->cplus_latched=1;f->r[reg]=value;return;}
    if(reg==0x3e){f->r[reg]&=~value;return;}
    if(reg>=0x10&&reg<0x20&&(reg&3)==0){
        assert(reg==0x10+4*(f->sends&3));
        f->sends++;
        f->r[reg]=(f->tx_stuck||f->cplus_latched)?value:value|0xa000;
        return;
    }
    if(reg==0x38&&(((value+16)&8191)==f->r[0x3a]))f->r[0x37]|=1;
    f->r[reg]=value;
}
static uint32_t now(void *ctx){return ((struct fixture *)ctx)->clock++;}
static int start(struct fixture *f,struct rtl8139 *d,struct network_link *l){
    struct rtl_io ops={f,read_reg,write_reg,now};
    return rtl8139_start(d,&ops,f->rx,0x10000,f->tx,0x20000,l);
}
static void prepare(struct fixture *f,unsigned start,unsigned status,unsigned length,unsigned bytes){
    for(unsigned i=0;i<4;i++)f->rx[(start+i)&8191]=(uint8_t)(i<2?status>>(8*i):length>>(8*(i-2)));
    for(unsigned i=0;i<bytes;i++)f->rx[(start+4+i)&8191]=(uint8_t)i;
    f->r[0x37]&=~1u;
    f->r[0x3a]=(start+((bytes+7)&~3u))&8191;
}
int main(void){
    static struct fixture f;
    struct rtl8139 d;struct network_link l;
    f.r[0]=0x52;f.r[1]=0x54;f.r[2]=0;f.r[3]=0x12;f.r[4]=0x34;f.r[5]=0x56;
    assert(start(&f,&d,&l));assert(d.running&&f.r[0x30]==0x10000&&f.r[0x3c]==0&&f.r[0xe0]==0);
    assert(l.mac[0]==0x52&&l.mac[5]==0x56&&!f.cplus_latched);
    uint8_t frame[1514],out[1514];memset(frame,0x5a,sizeof(frame));
    assert(l.send(l.context,frame,13)<0&&l.send(l.context,frame,1515)<0);
    for(unsigned i=0;i<9;i++)assert(l.send(l.context,frame,42)==0);
    assert(f.sends==9&&d.slot==1);
    for(unsigned i=0;i<60;i++)assert(f.tx[i]==(i<42?0x5a:0));
    assert(l.send(l.context,frame,1514)==0&&f.tx[1513]==0x5a);
    assert(l.recv(l.context,out,sizeof(out))==0);
    prepare(&f,0,1,64,64);
    assert(l.recv(l.context,out,sizeof(out))==60&&d.cursor==68);
    for(unsigned i=0;i<60;i++)assert(out[i]==i);
    assert(f.r[0x38]==52);
    /* payload crosses the ring end */
    d.cursor=8188;prepare(&f,8188,1,1518,1518);
    assert(l.recv(l.context,out,sizeof(out))==1514&&d.cursor==1520);
    for(unsigned i=0;i<1514;i++)assert(out[i]==(uint8_t)i);
    /* Partial DMA must not consume any data. */
    prepare(&f,d.cursor,1,64,8);
    unsigned old=d.cursor;assert(!l.recv(l.context,out,sizeof(out))&&d.cursor==old);
    prepare(&f,d.cursor,1,0xfff0,8);
    assert(!l.recv(l.context,out,sizeof(out))&&d.cursor==old);
    prepare(&f,d.cursor,1,1519,1519);
    assert(l.recv(l.context,out,sizeof(out))<0&&d.fault&&d.cursor==old);
    assert(rtl8139_stop(&d)&&!d.running&&f.r[0x3c]==0);
    f.sends=0;assert(start(&f,&d,&l));prepare(&f,0,1,64,64);
    assert(l.recv(l.context,out,59)<0&&d.fault);
    assert(rtl8139_stop(&d));
    f.sends=0;f.tx_stuck=1;assert(start(&f,&d,&l));
    assert(l.send(l.context,frame,60)<0&&d.fault);
    assert(rtl8139_stop(&d));f.tx_stuck=0;
    f.sends=0;f.reset_stuck=1;assert(!start(&f,&d,&l));assert(!d.running);
    f.reset_stuck=0;f.cplus_stuck=1;assert(!start(&f,&d,&l));assert(!d.running);
    f.cplus_stuck=0;assert(start(&f,&d,&l));
    f.stop_stuck=1;assert(!rtl8139_stop(&d)&&d.fault&&!d.running);
    puts("PASS: RTL8139 bounded reset/TX, padding, four descriptor slots, RX CRC stripping, ring wrap, partial/error frames, C+ mode latch, stop failure");
}
