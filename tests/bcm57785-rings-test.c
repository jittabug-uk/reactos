#include "bcm57785-rings.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct bcm_dma dma;
static struct bcm_rings rings;
static struct network_link link;
static const uint8_t mac[]={2,0,0,0,0,1};
static const uint32_t base=0x200000;
struct fixture {
    unsigned tx_prod,rx_prod,ret_cons;
    struct bcm_snapshot s;
    int failed;
};
static struct fixture f;
static int snapshot(void *ctx,struct bcm_snapshot *out){
    struct fixture *p=ctx;*out=p->s;return !p->failed;
}
static int notify(void *ctx,enum bcm_mailbox mb,unsigned n){
    struct fixture *p=ctx;
    if(p->failed)return 0;
    if(mb==BCM_TX_PRODUCER)p->tx_prod=n;
    else if(mb==BCM_RX_PRODUCER)p->rx_prod=n;
    else if(mb==BCM_RETURN_CONSUMER)p->ret_cons=n;
    else return 0;
    return 1;
}
static void reset(void){
    memset(&f,0,sizeof(f));
    struct bcm_ring_io io={&f,snapshot,notify};
    assert(!bcm_rings_prepare(&rings,&dma,UINT64_C(0xfffff000),&io));
    assert(!bcm_rings_prepare(&rings,&dma,base+1,&io));
    assert(bcm_rings_prepare(&rings,&dma,base,&io));
    assert(!f.rx_prod); /* preparation alone never notifies device */
    assert(bcm_rings_link(&rings,mac,&link));
    assert(f.rx_prod==511);
}
static unsigned enqueue_rx(const uint8_t *frame,unsigned bytes,unsigned flags){
    unsigned rx=f.s.rx_cons,ret=f.s.ret_prod;
    assert(rx!=f.rx_prod);
    struct bcm_rx_bd d=dma.rx[rx];unsigned id=d.index_len>>16;
    assert(d.addr_lo==base+offsetof(struct bcm_dma,rx_buf)+id*BCM_BUF_BYTES);
    assert((d.index_len&65535)==BCM_RX_DMA_BYTES&&d.type_flags==4&&id<BCM_RX_BUFFERS);
    if(bytes<=BCM_BUF_BYTES)memcpy(dma.rx_buf[id],frame,bytes);
    dma.ret[ret]=d;dma.ret[ret].index_len=(id<<16)|bytes;
    dma.ret[ret].type_flags=flags;
    f.s.rx_cons=(rx+1)%BCM_RX_COUNT;f.s.ret_prod=(ret+1)%BCM_RX_COUNT;
    return ret;
}
int main(void){
    uint8_t data[BCM_BUF_BYTES],out[BCM_BUF_BYTES];memset(data,0x5a,sizeof(data));
    /* Build 65's exact four TX descriptors consumed, zero receive
     * completions. Verify new offers require END and the RCB DMA size. */
    reset();
    for(unsigned i=0;i<BCM_RX_BUFFERS;i++){
        assert(dma.rx[i].index_len==((i<<16)|1536u)&&dma.rx[i].type_flags==4);
        assert(dma.rx[i].addr_hi==0&&dma.rx[i].addr_lo==
            base+offsetof(struct bcm_dma,rx_buf)+i*BCM_BUF_BYTES);
    }
    for(unsigned i=0;i<4;i++)assert(!link.send(link.context,data,64));
    f.s.tx_cons=4;assert(bcm_rings_poll(&rings));
    assert(rings.tx_prod==4&&rings.tx_cons==4&&rings.tx_submitted==4&&rings.tx_completed==4);
    assert(!rings.ret_cons&&!rings.ret_prod&&!rings.rx_fetched&&!rings.rx_delivered&&!rings.rx_dropped);
    assert(link.recv(link.context,out,sizeof(out))==0);
    enqueue_rx(data,64,4);assert(link.recv(link.context,out,sizeof(out))==60);
    assert(rings.rx_fetched==1&&rings.rx_completed==1&&rings.rx_delivered==1&&rings.ret_prod==1);
    enqueue_rx(data,64,0x404);assert(link.recv(link.context,out,sizeof(out))==0);
    assert(rings.rx_fetched==2&&rings.rx_completed==2&&rings.rx_dropped==1);
    reset();
    for(unsigned i=0;i<BCM_TX_COUNT-1;i++)assert(!link.send(link.context,data,14));
    assert(f.tx_prod==BCM_TX_COUNT-1&&link.send(link.context,data,14)<0);
    assert(dma.tx[0].addr_hi==0&&dma.tx[0].addr_lo==base+offsetof(struct bcm_dma,tx_buf));
    assert(dma.tx[0].len_flags==((60u<<16)|0x84));
    assert(!memcmp(dma.tx_buf[0],data,14));
    for(unsigned i=14;i<60;i++)assert(!dma.tx_buf[0][i]);
    /* Reclaim exactly those descriptors hardware reports. */
    f.s.tx_cons=BCM_TX_COUNT-1;
    for(unsigned i=0;i<1100;i++){
        assert(!link.send(link.context,data,1514));
        f.s.tx_cons=f.tx_prod;
    }
    assert(link.send(link.context,data,0)<0);
    assert(link.send(link.context,data,1515)<0);
    /* Run more than two complete ring revolutions, including CRC trimming. */
    for(unsigned i=0;i<1100;i++){
        data[0]=(uint8_t)i;enqueue_rx(data,64,4);
        assert(link.recv(link.context,out,sizeof(out))==60);
        assert(!memcmp(data,out,60)&&f.ret_cons==f.s.ret_prod);
    }
    unsigned previous=f.rx_prod;
    enqueue_rx(data,64,0x404);assert(link.recv(link.context,out,sizeof(out))==0);
    assert(f.rx_prod==(previous+1)%512);
    enqueue_rx(data,64,0x44);assert(link.recv(link.context,out,sizeof(out))==0);
    enqueue_rx(data,1519,4);assert(link.recv(link.context,out,sizeof(out))==0);
    enqueue_rx(data,64,4);assert(link.recv(link.context,out,10)==0);
    assert(link.recv(link.context,out,sizeof(out))==0);
    unsigned err=enqueue_rx(data,64,4);dma.ret[err].error_vlan=0x10000;
    assert(link.recv(link.context,out,sizeof(out))==0);
    data[12]=0x81;data[13]=0;enqueue_rx(data,64,4);
    assert(link.recv(link.context,out,sizeof(out))==0);data[12]=data[13]=0x5a;
    reset();enqueue_rx(data,64,0x24);assert(link.recv(link.context,out,sizeof(out))<0&&rings.fault);
    reset();f.s.ret_prod=1;assert(link.recv(link.context,out,sizeof(out))<0&&rings.fault);
    reset();f.s.rx_cons=1;f.s.ret_prod=2;assert(link.recv(link.context,out,sizeof(out))<0&&rings.fault);
    reset();
    /* Bad addresses, stale ownership, unexpected hardware indices are fatal. */
    unsigned j=enqueue_rx(data,64,4);dma.ret[j].addr_lo++;
    assert(link.recv(link.context,out,sizeof(out))<0&&rings.fault);
    assert(link.send(link.context,data,64)<0);
    reset();j=enqueue_rx(data,64,4);dma.ret[j].opaque^=1;
    assert(link.recv(link.context,out,sizeof(out))<0&&rings.fault);
    reset();j=enqueue_rx(data,64,4);dma.ret[j].index_len=(511u<<16)|64;
    assert(link.recv(link.context,out,sizeof(out))<0&&rings.fault);
    reset();f.s.tx_cons=1;assert(link.send(link.context,data,64)<0&&rings.fault);
    reset();f.s.rx_cons=512;assert(link.recv(link.context,out,sizeof(out))<0&&rings.fault);
    reset();f.failed=1;assert(link.send(link.context,data,64)<0&&rings.fault);
    reset();bcm_rings_detach(&rings);
    assert(!bcm_rings_link(&rings,mac,&link)&&link.send(link.context,data,64)<0);
    volatile uint32_t status[8]={0};struct bcm_snapshot s;
    status[2]=10u<<16;status[4]=(3u<<16)|20u;
    assert(bcm_legacy_status(status,&s)&&s.rx_cons==10&&s.tx_cons==3&&s.ret_prod==20);
    status[0]=4;assert(!bcm_legacy_status(status,&s));
    status[0]=0;status[2]=512u<<16;assert(!bcm_legacy_status(status,&s));
    puts("PASS: BCM57785 descriptor and status layouts, DMA bounds, TX full/wrap, RX wrap/FCS, stale cookies, bad addresses, fail closed");
}

