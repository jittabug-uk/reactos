/* Legacy RTL8139 register interface.
 * Hardware register definitions cross-checked against Realtek programming
 * guide (1999-01-15), ReactOS rtl8139/rtlhw.h and QEMU RTL8139 model.
 * Original bounded polling implementation; no NDIS source copied. */
#include "rtl8139.h"
enum {
    CMD=0x37, CAPR=0x38, CBR=0x3a, IMR=0x3c, ISR=0x3e,
    RCR=0x44, TCR=0x40, RBSTART=0x30, TSD=0x10, TSAD=0x20,
    CPLUS=0xe0, RX_EMPTY=1, TX_ENABLE=4, RX_ENABLE=8, RESET=16,
    TX_OWN=0x2000, TX_OK=0x8000
};
#define RX_MASK (RTL_RX_BYTES-1)
static uint32_t rd(struct rtl8139 *d,unsigned reg,unsigned width){
    return d->io.read(d->io.ctx,reg,width);
}
static void wr(struct rtl8139 *d,unsigned reg,unsigned width,uint32_t value){
    d->io.write(d->io.ctx,reg,width,value);
}
static void barrier(void){__asm__ volatile("mfence":::"memory");}
static int wait_reg(struct rtl8139 *d,unsigned reg,unsigned width,uint32_t mask,uint32_t value){
    uint32_t start=d->io.now_ms(d->io.ctx);
    for(unsigned i=0;i<1000000;i++){
        uint32_t v=rd(d,reg,width);
        if(v==(width==1?UINT8_MAX:width==2?UINT16_MAX:UINT32_MAX))return 0;
        if((v&mask)==value)return 1;
        if((uint32_t)(d->io.now_ms(d->io.ctx)-start)>=250)return 0;
        __asm__ volatile("pause");
    }
    return 0;
}
int rtl8139_stop(struct rtl8139 *d){
    if(!d||!d->io.write||!d->io.read)return 0;
    d->running=0;
    wr(d,IMR,2,0);
    wr(d,CMD,1,0);
    int ok=wait_reg(d,CMD,1,RX_ENABLE|TX_ENABLE|RESET,0);
    barrier();
    wr(d,ISR,2,0xffff);
    if(!ok)d->fault=1;
    return ok;
}
static int fault(struct rtl8139 *d){d->fault=1;return -1;}
static int send_frame(void *ctx,const uint8_t *buf,size_t n){
    struct rtl8139 *d=ctx;
    if(!d->running||d->fault||!buf||n<14||n>1514)return -1;
    unsigned slot=d->slot, reg=TSD+4*slot;
    if(!wait_reg(d,reg,4,TX_OWN,TX_OWN))return fault(d);
    unsigned length=n<60?60:(unsigned)n;
    for(unsigned i=0;i<length;i++)d->tx[i]=i<n?buf[i]:0;
    barrier();
    wr(d,TSAD+4*slot,4,d->tx_phys);
    wr(d,reg,4,length|(32u<<16));
    if(!wait_reg(d,reg,4,TX_OWN|TX_OK,TX_OWN|TX_OK))return fault(d);
    if(rd(d,reg,4)&0xe0004000u)return fault(d);
    wr(d,ISR,2,4);
    d->slot=(slot+1)&3;
    return 0;
}
static uint8_t ring_byte(struct rtl8139 *d,unsigned index){return d->rx[index&RX_MASK];}
static int recv_frame(void *ctx,uint8_t *buf,size_t capacity){
    struct rtl8139 *d=ctx;
    if(!d->running||d->fault||!buf)return -1;
    uint32_t is=rd(d,ISR,2),cmd=rd(d,CMD,1);
    /* RX FIFO/ring overflow, PCI error, RX error, timeout or missing device. */
    if(is&0xc052u||cmd==UINT8_MAX||(cmd&(RX_ENABLE|TX_ENABLE))!=(RX_ENABLE|TX_ENABLE))return fault(d);
    if(cmd&RX_EMPTY)return 0;
    unsigned head=rd(d,CBR,2)&RX_MASK, start=d->cursor;
    unsigned available=(head-start)&RX_MASK;
    if(available<4)return 0;
    barrier();
    unsigned status=ring_byte(d,start)|(unsigned)ring_byte(d,start+1)<<8;
    unsigned length=ring_byte(d,start+2)|(unsigned)ring_byte(d,start+3)<<8;
    if(length==0xfff0)return 0; /* receive still in progress */
    if(!(status&1)||(status&0x3e)||length<18||length>1518)return fault(d);
    unsigned advance=(length+7)&~3u;
    if(available<advance)return 0;
    unsigned frame=length-4; /* strip FCS; header is also excluded */
    if(frame>capacity)return fault(d);
    for(unsigned i=0;i<frame;i++)buf[i]=ring_byte(d,start+4+i);
    barrier();
    d->cursor=(start+advance)&RX_MASK;
    wr(d,CAPR,2,(uint16_t)(d->cursor-16));
    wr(d,ISR,2,1);
    return (int)frame;
}
int rtl8139_start(struct rtl8139 *d,const struct rtl_io *io,
                  volatile uint8_t *rx,uint32_t rx_phys,
                  volatile uint8_t *tx,uint32_t tx_phys,struct network_link *link){
    if(!d||!io||!io->read||!io->write||!io->now_ms||!link||!rx||!tx||
       !rx_phys||!tx_phys||(rx_phys&255)||(tx_phys&3)||
       rx_phys>UINT32_MAX-RTL_RX_STORAGE||tx_phys>UINT32_MAX-RTL_TX_STORAGE||
       (rx_phys<tx_phys+RTL_TX_STORAGE&&tx_phys<rx_phys+RTL_RX_STORAGE))return 0;
    *d=(struct rtl8139){.io=*io,.rx=rx,.tx=tx,.rx_phys=rx_phys,.tx_phys=tx_phys};
    if(rd(d,CMD,1)==UINT8_MAX)return 0;
    wr(d,IMR,2,0);wr(d,CMD,1,RESET);
    if(!wait_reg(d,CMD,1,RESET|RX_ENABLE|TX_ENABLE,0))goto failed;
    /* Reset has already cleared C+ mode. Do not write its command register:
       QEMU 10.2.1 and 11.2.0 latch C+ transmit mode on ANY write, including
       zero, so legacy TSD writes would no longer send Ethernet frames.
       Refuse unexpected active C+ engines rather than reconfigure them. */
    if(rd(d,CPLUS,2)&3u)goto failed;
    for(unsigned i=0;i<RTL_RX_STORAGE;i++)rx[i]=0;
    for(unsigned i=0;i<RTL_TX_STORAGE;i++)tx[i]=0;
    *link=(struct network_link){.context=d,.send=send_frame,.recv=recv_frame};
    unsigned nonzero=0;
    for(unsigned i=0;i<6;i++){link->mac[i]=(uint8_t)rd(d,i,1);nonzero|=link->mac[i];}
    if(!nonzero||(link->mac[0]&1))goto failed;
    barrier();
    wr(d,RBSTART,4,rx_phys);
    for(unsigned i=0;i<4;i++)wr(d,TSAD+4*i,4,tx_phys);
    wr(d,ISR,2,0xffff);
    wr(d,CMD,1,RX_ENABLE|TX_ENABLE);
    /* 8 KiB wrapping ring; only station/broadcast, no promiscuous mode.
       Maximum 1024-byte DMA burst, early RX threshold disabled. */
    wr(d,RCR,4,0x0000e60a);
    wr(d,TCR,4,0x03000600); /* standard interframe gap and DMA burst */
    wr(d,CAPR,2,0xfff0);
    if(!wait_reg(d,CMD,1,RX_ENABLE|TX_ENABLE,RX_ENABLE|TX_ENABLE))goto failed;
    d->running=1;return 1;
failed:
    d->fault=1;rtl8139_stop(d);return 0;
}
