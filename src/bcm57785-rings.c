/* Original implementation from BCM57785 Programmer's Reference Guide
 * 57785-PG103-R §§ Descriptor Rings, Status Block, Endian Control;
 * tables 8, 9, 11, 12, 14 and 81, pp. 71, 74–79, 187.
 * See README for mode restrictions and outstanding hardware integration. */
#include "bcm57785-rings.h"
#include <stddef.h>
_Static_assert(sizeof(struct bcm_tx_bd)==16,"TX descriptor size");
_Static_assert(sizeof(struct bcm_rx_bd)==32,"RX descriptor size");
_Static_assert(offsetof(struct bcm_rx_bd,opaque)==28,"RX opaque offset");
_Static_assert(offsetof(struct bcm_dma,tx)%4096==0,"TX ring alignment");
_Static_assert(offsetof(struct bcm_dma,rx)%4096==0,"RX ring alignment");
_Static_assert(offsetof(struct bcm_dma,ret)%4096==0,"return ring alignment");
_Static_assert(offsetof(struct bcm_dma,status)%64==0,"status alignment");
#define BCM_END 0x0004u
#define BCM_COAL_NOW 0x0080u
#define BCM_FRAME_ERROR 0x0400u
#define BCM_VLAN 0x0040u
#define BCM_OTHER_RING 0x0820u
#define BCM_STATUS_ERROR 0x0004u
#define BCM_FCS 4u
static unsigned advance(unsigned a,unsigned count){return (a+1u)&(count-1u);}
static unsigned distance(unsigned from,unsigned to,unsigned count){return (to-from)&(count-1u);}
static int fail(struct bcm_rings *r){r->fault=1;r->active=0;return 0;}
static uint32_t rx_addr(const struct bcm_rings *r,unsigned i){
    return r->phys+(uint32_t)offsetof(struct bcm_dma,rx_buf)+i*BCM_BUF_BYTES;
}
static uint32_t tx_addr(const struct bcm_rings *r,unsigned i){
    return r->phys+(uint32_t)offsetof(struct bcm_dma,tx_buf)+i*BCM_BUF_BYTES;
}
static void zero(volatile void *p,size_t n){
    volatile uint8_t *b=p;for(size_t i=0;i<n;i++)b[i]=0;
}
static int post(struct bcm_rings *r,unsigned id){
    if(id>=BCM_RX_BUFFERS||r->rx_owner[id]||
       advance(r->rx_prod,BCM_RX_COUNT)==r->rx_cons||r->next_cookie==UINT32_MAX)return fail(r);
    unsigned slot=r->rx_prod;
    volatile struct bcm_rx_bd *d=&r->dma->rx[slot];
    uint32_t cookie=++r->next_cookie;
    d->addr_hi=0;d->addr_lo=rx_addr(r,id);
    /* Both reference drivers set END on each single-buffer RX offer.
     * Match the 57765-family TG3 standard DMA length in the RCB. */
    d->index_len=(id<<16)|BCM_RX_DMA_BYTES;d->type_flags=BCM_END;
    d->checksums=0;d->error_vlan=0;d->rss=0;d->opaque=cookie;
    r->cookie[id]=cookie;r->rx_owner[id]=1;r->rx_id[slot]=(uint16_t)id;
    r->rx_prod=advance(slot,BCM_RX_COUNT);return 1;
}
int bcm_rings_prepare(struct bcm_rings *r,volatile struct bcm_dma *d,uint64_t phys,
                      const struct bcm_ring_io *io){
    if(!r||!d||!io||!io->snapshot||!io->notify||!phys||
       (phys&4095u)||((uintptr_t)d&4095u)||
       phys>UINT64_C(0x100000000)-sizeof(*d))return 0;
    uintptr_t rp=(uintptr_t)r,dp=(uintptr_t)d;
    if(rp>UINTPTR_MAX-sizeof(*r)||dp>UINTPTR_MAX-sizeof(*d)||
       (rp<dp+sizeof(*d)&&dp<rp+sizeof(*r)))return 0;
    /* Copy callbacks before clearing either allocation. */
    struct bcm_ring_io callbacks=*io;
    zero(r,sizeof(*r));zero(d,sizeof(*d));
    r->dma=d;r->phys=(uint32_t)phys;r->io=callbacks;
    for(unsigned i=0;i<BCM_RX_BUFFERS;i++)if(!post(r,i))return 0;
    r->prepared=1;return 1;
}
static int bell(struct bcm_rings *r,enum bcm_mailbox mb,unsigned n){
    __atomic_thread_fence(__ATOMIC_RELEASE);
    return r->io.notify(r->io.ctx,mb,n)?1:fail(r);
}
static int refresh(struct bcm_rings *r,struct bcm_snapshot *s){
    if(!r->active||r->fault)return 0;
    if(!r->io.snapshot(r->io.ctx,s)||s->tx_cons>=BCM_TX_COUNT||
       s->rx_cons>=BCM_RX_COUNT||s->ret_prod>=BCM_RX_COUNT||
       distance(r->tx_cons,s->tx_cons,BCM_TX_COUNT)>distance(r->tx_cons,r->tx_prod,BCM_TX_COUNT)||
       distance(r->rx_cons,s->rx_cons,BCM_RX_COUNT)>distance(r->rx_cons,r->rx_prod,BCM_RX_COUNT))return fail(r);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    r->tx_completed+=distance(r->tx_cons,s->tx_cons,BCM_TX_COUNT);
    r->tx_cons=s->tx_cons;
    while(r->rx_cons!=s->rx_cons){
        unsigned id=r->rx_id[r->rx_cons];
        if(id>=BCM_RX_BUFFERS||r->rx_owner[id]!=1)return fail(r);
        r->rx_owner[id]=2;r->rx_fetched++;r->rx_inflight++;r->rx_cons=advance(r->rx_cons,BCM_RX_COUNT);
    }
    if(distance(r->ret_cons,s->ret_prod,BCM_RX_COUNT)>r->rx_inflight)return fail(r);
    r->ret_prod=s->ret_prod;
    return 1;
}
int bcm_rings_poll(struct bcm_rings *r){
    struct bcm_snapshot s;return r&&refresh(r,&s);
}
static int send(void *ctx,const uint8_t *p,size_t n){
    struct bcm_rings *r=ctx;struct bcm_snapshot s;
    if(!p||n<BCM_MIN_FRAME||n>BCM_MAX_FRAME||!refresh(r,&s))return -1;
    unsigned slot=r->tx_prod,next=advance(slot,BCM_TX_COUNT);
    if(next==r->tx_cons)return -1; /* no available descriptor; never overwrite */
    for(size_t i=0;i<n;i++)r->dma->tx_buf[slot][i]=p[i];
    /* Explicitly zero-pad runts to Ethernet minimum length (excluding FCS). */
    for(size_t i=n;i<60;i++)r->dma->tx_buf[slot][i]=0;
    if(n<60)n=60;
    volatile struct bcm_tx_bd *d=&r->dma->tx[slot];
    d->addr_hi=0;d->addr_lo=tx_addr(r,slot);
    d->len_flags=((uint32_t)n<<16)|BCM_END|BCM_COAL_NOW;d->vlan=0;
    r->tx_prod=next;
    if(!bell(r,BCM_TX_PRODUCER,next))return -1;
    r->tx_submitted++;return 0;
}
static int recv(void *ctx,uint8_t *p,size_t capacity){
    struct bcm_rings *r=ctx;struct bcm_snapshot s;
    if(!p||!capacity||!refresh(r,&s))return -1;
    if(r->ret_cons==s.ret_prod)return 0;
    volatile struct bcm_rx_bd *d=&r->dma->ret[r->ret_cons];
    uint32_t il=d->index_len,flags=d->type_flags&0xffff;
    unsigned id=il>>16,n=il&0xffff;
    /* Trust only buffers we own, whose original offer was fetched, and
       whose address and generation were echoed by the NIC. */
    if(id>=BCM_RX_BUFFERS||r->rx_owner[id]!=2||d->opaque!=r->cookie[id]||
       d->addr_hi||d->addr_lo!=rx_addr(r,id)||!(flags&BCM_END)||(flags&BCM_OTHER_RING)){
        fail(r);return -1;
    }
    /* Normal frame errors and unsupported VLANs drop; never hand partial
       bytes, CRC, or oversized frames to the protocol stack. */
    int valid=!(flags&(BCM_FRAME_ERROR|BCM_VLAN))&&!(d->error_vlan&0xffff0000u)&&n>=BCM_MIN_FRAME+BCM_FCS&&
              n<=BCM_MAX_FRAME+BCM_FCS&&n-BCM_FCS<=capacity;
    if(valid){
        unsigned type=((unsigned)r->dma->rx_buf[id][12]<<8)|r->dma->rx_buf[id][13];
        if(type==0x8100u||type==0x88a8u)valid=0;
    }
    if(valid)for(unsigned i=0;i<n-BCM_FCS;i++)p[i]=r->dma->rx_buf[id][i];
    r->rx_completed++;
    if(valid)r->rx_delivered++;else r->rx_dropped++;
    r->rx_owner[id]=0;r->rx_inflight--;
    r->ret_cons=advance(r->ret_cons,BCM_RX_COUNT);
    if(!post(r,id)||!bell(r,BCM_RETURN_CONSUMER,r->ret_cons)||
       !bell(r,BCM_RX_PRODUCER,r->rx_prod))return -1;
    return valid?(int)(n-BCM_FCS):0;
}
int bcm_rings_link(struct bcm_rings *r,const uint8_t mac[6],struct network_link *out){
    if(!r||!mac||!out||!r->prepared||r->fault||r->active||(mac[0]&1))return 0;
    unsigned nonzero=0;for(unsigned i=0;i<6;i++)nonzero|=mac[i];if(!nonzero)return 0;
    /* Single activation. Caller has verified zero hardware indices and all
       RCBs/mode settings. Never turn a detached session back on. */
    r->prepared=0;r->active=1;
    if(!bell(r,BCM_RX_PRODUCER,r->rx_prod))return 0;
    out->context=r;out->send=send;out->recv=recv;
    for(unsigned i=0;i<6;i++)out->mac[i]=mac[i];
    return 1;
}
void bcm_rings_detach(struct bcm_rings *r){if(r){r->active=0;r->prepared=0;}}
int bcm_legacy_status(const volatile uint32_t words[8],struct bcm_snapshot *s){
    if(!words||!s)return 0;
    /* Read ordered/coherent DMA only; backend must ensure no concurrent
       status update across snapshot. Table 14: legacy, RSS/EAV disabled. */
    if(words[0]&BCM_STATUS_ERROR)return 0;
    uint32_t rx=words[2],txret=words[4];
    s->rx_cons=rx>>16;s->tx_cons=txret>>16;s->ret_prod=txret&0xffff;
    return s->rx_cons<BCM_RX_COUNT&&s->tx_cons<BCM_TX_COUNT&&s->ret_prod<BCM_RX_COUNT;
}

