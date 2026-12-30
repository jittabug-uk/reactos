/* Independent implementation of AR9002 register/descriptor facts:
 * Linux ath9k mac.h, ar9002_mac.c, reg.h and mac.c.
 * No physical MMIO backend is authorized by this module. */
#include "ar9287-tx.h"
#include <stddef.h>
#define TXDP(q) (0x0800u+4u*(q))
#define TXE 0x0840u
#define TXD 0x0880u
#define QSTS(q) (0x0a00u+4u*(q))
#define QUEUES 10u
#define QMASK 0x3ffu
_Static_assert(sizeof(struct ar9287_tx_desc)==128,"TX descriptor stride");
_Static_assert(offsetof(struct ar9287_tx_desc,status)==56,"TX status offset");
static int same(const void *a,const void *b,unsigned n)
{
    const uint8_t *x=a,*y=b;
    while(n--) if(*x++!=*y++) return 0;
    return 1;
}
static int mac(const uint8_t *a)
{
    unsigned v=0;
    for(unsigned i=0;i<6;i++) v|=a[i];
    return v && !(a[0]&1u);
}
static int page(uint32_t p){return p>=0x100000u && !(p&0xfffu);}
int ar9287_tx_prepare(const struct ar9287_tx_plan *p,struct ar9287_tx_desc *d,uint8_t *f)
{
    if(!p||!d||!f||!page(p->desc_phys)||!page(p->buf_phys)||p->desc_phys==p->buf_phys||
       !mac(p->station)||!mac(p->bssid)||same(p->station,p->bssid,6)||
       p->channel<1||p->channel>13||(p->chain!=1&&p->chain!=2&&p->chain!=3)||
       p->power>63||p->sequence>4095||!p->airtime||p->airtime>0x7fff) return 0;
    *d=(struct ar9287_tx_desc){0};
    for(unsigned i=0;i<AR9287_AUTH_BYTES;i++) f[i]=0;
    f[0]=0xb0; /* management authentication, no DS/protection/fragment flags */
    for(unsigned i=0;i<6;i++){f[4+i]=p->bssid[i];f[10+i]=p->station[i];f[16+i]=p->bssid[i];}
    f[22]=(uint8_t)(p->sequence<<4);f[23]=(uint8_t)(p->sequence>>4);
    f[26]=1; /* open-system algorithm 0, transaction 1, status 0 */
    d->data=p->buf_phys;
    d->ctl[0]=(AR9287_AUTH_BYTES+4u)|((uint32_t)p->power<<16)|(1u<<24);
    d->ctl[1]=AR9287_AUTH_BYTES;
    d->ctl[2]=(1u<<16)|(1u<<15); /* one try, duration update */
    d->ctl[3]=0x0b; /* 6 Mbps OFDM */
    d->ctl[4]=p->airtime;
    d->ctl[7]=(uint32_t)p->chain<<2;
    return 1;
}
struct tx_exec {
    const struct ar9287_tx_io *io;
    const struct ar9287_tx_plan *p;
    struct ar9287_tx_trace *t;
    unsigned master;
};
static int guarded(struct tx_exec *x){return x->io->guard(x->io->ctx,x->p,x->master)==1;}
static int rd(struct tx_exec *x,unsigned reg,uint32_t *v)
{
    x->t->reg=reg;x->t->observed=UINT32_MAX;
    if(!guarded(x)||x->io->read(x->io->ctx,reg,v)!=1)return 0;
    x->t->observed=*v;return *v!=UINT32_MAX;
}
static int wr(struct tx_exec *x,unsigned reg,uint32_t v)
{
    x->t->reg=reg;x->t->observed=v;
    return guarded(x)&&x->io->write(x->io->ctx,reg,v)==1;
}
static int eq(struct tx_exec *x,unsigned reg,uint32_t mask,uint32_t expected)
{
    uint32_t v;return rd(x,reg,&v)&&(v&mask)==expected;
}
static int idle(struct tx_exec *x,unsigned staged)
{
    if(!eq(x,TXE,QMASK,0)||!eq(x,TXD,QMASK,0))return 0;
    for(unsigned q=0;q<QUEUES;q++)
        if(!eq(x,QSTS(q),3,0)||(!(staged&&q==0)&&!eq(x,TXDP(q),~0u,0)))return 0;
    return 1;
}
/* AR9002 legacy DCF, one non-beacon queue, no CBR, ready timer or
 * channel-time burst. Register facts checked against ath9k v6.12
 * reg.h/mac.c. Preserve reserved bits; check every write. This
 * inactive setup does not certify global slot/SIFS/EIFS timing. */
static int rxset(struct tx_exec *x,unsigned reg,uint32_t mask,uint32_t value){
    uint32_t v;return rd(x,reg,&v)&&wr(x,reg,(v&~mask)|value)&&eq(x,reg,mask,value);
}
static int queue_stage(struct tx_exec *x){
    /* Disconnect all queue mappings before staging D0. */
    for(unsigned q=0;q<QUEUES;q++)if(!rxset(x,0x1000+4*q,QMASK,0))return 0;
    if(!rxset(x,0x1040,0x0fffffff,15u|(1023u<<10)|(2u<<20))||
       !rxset(x,0x1080,0x000fff0f,1u|(1u<<8)|(1u<<14))||
       !rxset(x,0x08c0,UINT32_MAX,0)||
       !rxset(x,0x0900,0x01ffffff,0)||
       !rxset(x,0x10c0,0x001fffff,0)||
       !rxset(x,0x09c0,0xfff,0x800)||
       !rxset(x,0x1100,0x00ffd3ff,0x1102)||
       !rxset(x,0x1000,QMASK,1))return 0;
    return idle(x,0);
}
static int queue_unmap(struct tx_exec *x){
    if(!rxset(x,0x1000,QMASK,0))return 0;
    for(unsigned q=0;q<QUEUES;q++)if(!eq(x,0x1000+4*q,QMASK,0))return 0;
    return 1;
}
enum ar9287_tx_result ar9287_tx_run(const struct ar9287_tx_plan *p,
    struct ar9287_tx_desc *d,uint8_t *f,const struct ar9287_tx_io *io,struct ar9287_tx_trace *t)
{
    struct ar9287_tx_desc expected;
    uint8_t frame[AR9287_AUTH_BYTES];
    uint32_t v,s;
    if(!t)return AR_TX_REFUSED;
    *t=(struct ar9287_tx_trace){.phase=AR_TX_PREFLIGHT};
    if(!d||!f||!io||!io->guard||!io->arena||!io->read||!io->write||
       !io->set_master||!io->drained||!io->sync||!io->wait_ms||!io->isolate||
       !ar9287_tx_prepare(p,&expected,frame))return AR_TX_REFUSED;
    if(!io->guard(io->ctx,p,0)||!io->arena(io->ctx,p,d,f)||!io->drained(io->ctx))return AR_TX_REFUSED;
    struct tx_exec x={io,p,t,0};
    if(!idle(&x,0))goto fail;
    t->phase=AR_TX_QUEUE;
    if(!queue_stage(&x))goto fail;
    *d=expected;for(unsigned i=0;i<sizeof(frame);i++)f[i]=frame[i];
    t->phase=AR_TX_STAGE;
    if(!io->sync(io->ctx,1)||!guarded(&x)||
       !wr(&x,TXDP(0),p->desc_phys)||!eq(&x,TXDP(0),~0u,p->desc_phys)||
       !idle(&x,1))goto fail;
    t->phase=AR_TX_MASTER;
    if(!io->set_master(io->ctx,1))goto fail;
    x.master=1;if(!guarded(&x))goto fail;
    t->phase=AR_TX_START;
    if(!wr(&x,TXE,1))goto fail;
    t->phase=AR_TX_WAIT;
    for(t->polls=0;t->polls<AR9287_TX_POLLS;t->polls++){
        if(!io->wait_ms(io->ctx)||!guarded(&x)||!rd(&x,TXE,&v)||
           (v&(QMASK&~1u))||!rd(&x,QSTS(0),&s)||(s&3u)>1u)goto fail;
        for(unsigned q=1;q<QUEUES;q++)
            if(!eq(&x,QSTS(q),3,0)||!eq(&x,TXDP(q),~0u,0))goto fail;
        if(!(v&1u)&&!(s&3u))break;
    }
    if(t->polls==AR9287_TX_POLLS)goto fail;
    t->phase=AR_TX_STOP;
    if(!guarded(&x)||!wr(&x,TXD,1)||!eq(&x,TXE,QMASK,0)||
       !eq(&x,QSTS(0),3,0)||!wr(&x,TXD,0)||!eq(&x,TXD,QMASK,0))goto fail;
    t->phase=AR_TX_ISOLATE;
    if(!io->set_master(io->ctx,0))goto fail;
    x.master=0;
    if(!guarded(&x)||!io->drained(io->ctx)||
       !wr(&x,TXDP(0),0)||!idle(&x,0)||!queue_unmap(&x)||!io->sync(io->ctx,0))goto fail;
    if(!io->isolate(io->ctx))goto fail;
    t->isolated=1;t->rf_quiet=1;
    t->status1=d->status[1];t->status9=d->status[9];
    if(!same(d,&expected,offsetof(struct ar9287_tx_desc,status))||
       !same(d->pad,expected.pad,sizeof(d->pad))||!same(f,frame,sizeof(frame))||
       !(t->status9&1u)||(t->status9&((3u<<21)|(1u<<17)))||
       (d->status[0]&(1u<<30))||(t->status1&0x000f000cu))goto fail;
    if((t->status1&3u)==1u){t->phase=AR_TX_COMPLETE;return AR_TX_ACKED;}
    if((t->status1&3u)==2u){t->phase=AR_TX_COMPLETE;return AR_TX_NO_ACK;}
fail:
    t->quarantine=1;
    /* Do not issue MMIO after guard or device failure. Independent isolation
     * must verify radio silence and bus mastering off. */
    if(!t->isolated){(void)io->set_master(io->ctx,0);
        if(io->isolate(io->ctx)){t->rf_quiet=1;t->isolated=io->drained(io->ctx)!=0;}}
    return AR_TX_REFUSED;
}
