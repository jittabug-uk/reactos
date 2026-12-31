/* Independent implementation of AR9002 register/descriptor facts:
 * Linux ath9k mac.h, ar9002_mac.c, reg.h and mac.c.
 * Physical MMIO is restricted by the independent backend. */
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
static int plan_valid(const struct ar9287_tx_plan *p){
    return p&&page(p->desc_phys)&&page(p->buf_phys)&&p->desc_phys!=p->buf_phys&&
       mac(p->station)&&mac(p->bssid)&&!same(p->station,p->bssid,6)&&
       p->channel>=1&&p->channel<=13&&(p->chain==1||p->chain==2||p->chain==3)&&
       p->power<=63&&p->sequence<=4095&&p->airtime&&p->airtime<=0x7fff;
}
static void descriptor(const struct ar9287_tx_plan *p,struct ar9287_tx_desc *d,unsigned n){
    *d=(struct ar9287_tx_desc){0};
    d->data=p->buf_phys;
    d->ctl[0]=(n+4u)|((uint32_t)p->power<<16)|(1u<<24);
    d->ctl[1]=n;
    d->ctl[2]=(1u<<16)|(1u<<15); /* one try, duration update */
    d->ctl[3]=0x0b; /* 6 Mbps OFDM */
    d->ctl[4]=p->airtime;
    d->ctl[7]=(uint32_t)p->chain<<2;
    /* No hardware cipher or key index: CCMP already applied by software. */
}
int ar9287_tx_prepare(const struct ar9287_tx_plan *p,struct ar9287_tx_desc *d,uint8_t *f){
    if(!d||!f||!plan_valid(p))return 0;
    for(unsigned i=0;i<AR9287_AUTH_BYTES;i++)f[i]=0;
    f[0]=0xb0;
    for(unsigned i=0;i<6;i++){f[4+i]=p->bssid[i];f[10+i]=p->station[i];f[16+i]=p->bssid[i];}
    f[22]=(uint8_t)(p->sequence<<4);f[23]=(uint8_t)(p->sequence>>4);
    f[26]=1;
    descriptor(p,d,AR9287_AUTH_BYTES);return 1;
}
int ar9287_tx_prepare_protected(const struct ar9287_tx_plan *p,struct ar9287_tx_desc *d,
                               const uint8_t *f,unsigned n){
    if(!d||!f||!plan_valid(p)||n<48||n>AR9287_TX_WIRE_MAX||
       f[0]!=8||f[1]!=0x41||!same(f+4,p->bssid,6)||!same(f+10,p->station,6)||
       f[22]!=(uint8_t)(p->sequence<<4)||f[23]!=(uint8_t)(p->sequence>>4)||
       f[26]||f[27]!=0x20||!(f[24]|f[25]|f[28]|f[29]|f[30]|f[31]))return 0;
    unsigned dest=0;for(unsigned i=16;i<22;i++)dest|=f[i];
    if(!dest)return 0;
    descriptor(p,d,n);return 1;
}
static unsigned be16(const uint8_t *p){return (unsigned)p[0]<<8|p[1];}
static int nz(const uint8_t *p,unsigned n){while(n--)if(*p++)return 1;return 0;}
static const uint8_t station_rsn[]={1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
static int header(const struct ar9287_tx_plan *p,const uint8_t *f){
    return same(f+4,p->bssid,6)&&same(f+10,p->station,6)&&same(f+16,p->bssid,6)&&
        f[22]==(uint8_t)(p->sequence<<4)&&f[23]==(uint8_t)(p->sequence>>4)&&!f[2]&&!f[3];
}
int ar9287_tx_prepare_assoc(const struct ar9287_tx_plan *p,struct ar9287_tx_desc *d,
                            const uint8_t *f,unsigned n){
    if(!d||!f||!plan_valid(p)||n<56||n>128||f[0]||f[1]||!header(p,f)||
       f[24]!=0x11||f[25]||f[26]!=1||f[27])return 0;
    unsigned pos=28;
    /* The narrow station's request contains SSID, rates, optional extended
     * rates, and exactly one WPA2-PSK/CCMP RSN IE in that order. */
    if(f[pos++]||!f[pos]||f[pos]>32||f[pos]>n-pos-1)return 0;
    pos+=1+f[pos];
    unsigned total=0,found6=0,seen=0;
    for(unsigned k=0;k<2;k++){
        if(k&&pos<n&&f[pos]!=50)break;
        if(n-pos<2||f[pos++]!=(k?50:1))return 0;
        unsigned count=f[pos++];
        if(!count||count>8||count>n-pos||total+count>12)return 0;
        for(unsigned i=0;i<count;i++){
            static const uint8_t rates[]={2,4,11,22,12,18,24,36,48,72,96,108};
            unsigned rate=f[pos++]&127u,j=0;
            while(j<sizeof(rates)&&rate!=rates[j])j++;
            if(j==sizeof(rates)||(seen&(1u<<j)))return 0;
            seen|=1u<<j;found6|=rate==12;
        }
        total+=count;
    }
    if(!found6||n-pos!=22||f[pos]!=48||f[pos+1]!=20||
       !same(f+pos+2,station_rsn,sizeof(station_rsn)))return 0;
    descriptor(p,d,n);return 1;
}
unsigned ar9287_tx_eapol(const struct ar9287_tx_plan *p,const uint8_t *e,unsigned n,
                          uint8_t f[AR9287_EAPOL_WIRE_MAX]){
    /* M2/M4 only: caller owns exact current-key MIC and replay validation.
     * Do not allow general plaintext data or arbitrary EAPOL messages. */
    if(!f||!e||f==e||!plan_valid(p)||(n!=121&&n!=99)||
       (e[0]!=1&&e[0]!=2)||e[1]!=3||be16(e+2)!=n-4||e[4]!=2||
       be16(e+5)!=(n==121?0x010a:0x030a)||be16(e+7)||
       be16(e+97)!=n-99||!nz(e+81,16)||nz(e+49,32))return 0;
    if(n==121){
        if(!nz(e+17,32)||e[99]!=48||e[100]!=20||
           !same(e+101,station_rsn,sizeof(station_rsn)))return 0;
    }else if(nz(e+17,32))return 0;
    for(unsigned i=0;i<32;i++)f[i]=0;
    f[0]=8;f[1]=1;
    for(unsigned i=0;i<6;i++){f[4+i]=p->bssid[i];f[10+i]=p->station[i];f[16+i]=p->bssid[i];}
    f[22]=(uint8_t)(p->sequence<<4);f[23]=(uint8_t)(p->sequence>>4);
    f[24]=0xaa;f[25]=0xaa;f[26]=3;f[30]=0x88;f[31]=0x8e;
    for(unsigned i=0;i<n;i++)f[32+i]=e[i];
    return 32+n;
}
struct tx_exec {
    const struct ar9287_tx_io *io;
    const struct ar9287_tx_plan *p;
    struct ar9287_tx_trace *t;
    unsigned master;
    const uint8_t *frame;unsigned len;
    ar9287_tx_authorize authorize;
};
static int guarded(struct tx_exec *x){return x->io->guard(x->io->ctx,x->p,x->master)==1&&
    (!x->authorize||x->authorize(x->io->ctx,x->p,x->frame,x->len)==1);}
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
static enum ar9287_tx_result run(const struct ar9287_tx_plan *p,
    struct ar9287_tx_desc *d,uint8_t *f,const struct ar9287_tx_io *io,struct ar9287_tx_trace *t,
    const struct ar9287_tx_desc *expected,const uint8_t *frame,unsigned n,ar9287_tx_authorize authorize,const struct ar9287_tx_rx_io *rx)
{
    uint32_t v,s;
    if(!t)return AR_TX_REFUSED;
    *t=(struct ar9287_tx_trace){.phase=AR_TX_PREFLIGHT};
    if(!d||!f||!io||!io->guard||!io->arena||!io->read||!io->write||
       !io->set_master||!io->drained||!io->sync||!io->wait_ms||!io->isolate||
       !expected||!frame||!n||(rx&&(!rx->stage||!rx->start||!rx->stop||!rx->collect)))return AR_TX_REFUSED;
    struct tx_exec x={.io=io,.p=p,.t=t,.frame=frame,.len=n,.authorize=authorize};
    if(!guarded(&x)||!io->arena(io->ctx,p,d,f)||!io->drained(io->ctx))return AR_TX_REFUSED;
    if(!idle(&x,0))goto fail;
    t->phase=AR_TX_QUEUE;
    if(!queue_stage(&x))goto fail;
    *d=*expected;for(unsigned i=0;i<n;i++)f[i]=frame[i];
    t->phase=AR_TX_STAGE;
    if(!io->sync(io->ctx,1)||!guarded(&x)||
       !wr(&x,TXDP(0),p->desc_phys)||!eq(&x,TXDP(0),~0u,p->desc_phys)||
       !idle(&x,1))goto fail;
    if(rx){t->phase=AR_TX_RX_STAGE;if(!guarded(&x)||!rx->stage(io->ctx)||!guarded(&x))goto fail;}
    t->phase=AR_TX_MASTER;
    if(!io->set_master(io->ctx,1))goto fail;
    x.master=1;if(!guarded(&x))goto fail;
    if(rx){t->phase=AR_TX_RX_START;if(!guarded(&x)||!rx->start(io->ctx)||!guarded(&x))goto fail;}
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
    if(rx){t->phase=AR_TX_RX_STOP;if(!guarded(&x)||!rx->stop(io->ctx)||!guarded(&x))goto fail;}
    t->phase=AR_TX_ISOLATE;
    if(!io->set_master(io->ctx,0))goto fail;
    x.master=0;
    if(!guarded(&x)||!io->drained(io->ctx)||
       !wr(&x,TXDP(0),0)||!idle(&x,0)||!queue_unmap(&x)||!io->sync(io->ctx,0))goto fail;
    if(rx){t->phase=AR_TX_RX_COLLECT;if(!guarded(&x)||!rx->collect(io->ctx)||!guarded(&x))goto fail;}
    if(!io->isolate(io->ctx))goto fail;
    t->isolated=1;t->rf_quiet=1;
    t->status1=d->status[1];t->status9=d->status[9];
    if(!same(d,expected,offsetof(struct ar9287_tx_desc,status))||
       !same(d->pad,expected->pad,sizeof(d->pad))||!same(f,frame,n)||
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

enum ar9287_tx_result ar9287_tx_run(const struct ar9287_tx_plan *p,
    struct ar9287_tx_desc *d,uint8_t *f,const struct ar9287_tx_io *io,struct ar9287_tx_trace *t){
    struct ar9287_tx_desc expected;uint8_t frame[AR9287_AUTH_BYTES];
    if(t)*t=(struct ar9287_tx_trace){.phase=AR_TX_PREFLIGHT};
    if(!ar9287_tx_prepare(p,&expected,frame))return AR_TX_REFUSED;
    return run(p,d,f,io,t,&expected,frame,sizeof(frame),0,0);
}
enum ar9287_tx_result ar9287_tx_run_exchange(const struct ar9287_tx_plan *p,
    struct ar9287_tx_desc *d,uint8_t *f,const struct ar9287_tx_io *io,
    const struct ar9287_tx_rx_io *rx,struct ar9287_tx_trace *t){
    struct ar9287_tx_desc expected;uint8_t frame[AR9287_AUTH_BYTES];
    if(t)*t=(struct ar9287_tx_trace){.phase=AR_TX_PREFLIGHT};
    if(!rx||!ar9287_tx_prepare(p,&expected,frame))return AR_TX_REFUSED;
    return run(p,d,f,io,t,&expected,frame,sizeof(frame),0,rx);
}
enum ar9287_tx_result ar9287_tx_run_protected(const struct ar9287_tx_plan *p,
    struct ar9287_tx_desc *d,uint8_t *f,const struct ar9287_tx_io *io,struct ar9287_tx_trace *t,
    const uint8_t *wire,unsigned n,ar9287_tx_authorize authorize){
    struct ar9287_tx_desc expected;
    uint8_t frame[AR9287_TX_WIRE_MAX];
    if(t)*t=(struct ar9287_tx_trace){.phase=AR_TX_PREFLIGHT};
    if(!authorize||wire==f||!ar9287_tx_prepare_protected(p,&expected,wire,n))return AR_TX_REFUSED;
    /* Snapshot into non-DMA memory; compare after verified stop and drain. */
    for(unsigned i=0;i<n;i++)frame[i]=wire[i];
    return run(p,d,f,io,t,&expected,frame,n,authorize,0);
}

enum ar9287_tx_result ar9287_tx_run_handshake(const struct ar9287_tx_plan *p,
    struct ar9287_tx_desc *d,uint8_t *f,const struct ar9287_tx_io *io,struct ar9287_tx_trace *t,
    const uint8_t *wire,unsigned n,unsigned eapol,ar9287_tx_authorize authorize){
    struct ar9287_tx_desc expected;
    uint8_t frame[AR9287_EAPOL_WIRE_MAX];
    if(t)*t=(struct ar9287_tx_trace){.phase=AR_TX_PREFLIGHT};
    if(!wire||!authorize||wire==f||eapol>1)return AR_TX_REFUSED;
    if(eapol){
        n=ar9287_tx_eapol(p,wire,n,frame);
        if(!n)return AR_TX_REFUSED;
        descriptor(p,&expected,n);
    }else{
        if(!ar9287_tx_prepare_assoc(p,&expected,wire,n))return AR_TX_REFUSED;
        for(unsigned i=0;i<n;i++)frame[i]=wire[i];
    }
    return run(p,d,f,io,t,&expected,frame,n,authorize,0);
}

/* Independently checked against ath9k v6.12 reg.h and mac.c. A
 * read-modify-write must preserve bits outside the queue policy mask. */
int ar9287_tx_reg_readable(unsigned r){
    if(r&3u)return 0;
    return (r>=0x800&&r<=0x824)||(r>=0xa00&&r<=0xa24)||
        (r>=0x1000&&r<=0x1024)||r==0x840||r==0x880||
        r==0x1040||r==0x1080||r==0x8c0||r==0x900||
        r==0x10c0||r==0x9c0||r==0x1100;
}
int ar9287_tx_reg_writable(const struct ar9287_tx_plan *p,unsigned master,
                          unsigned r,uint32_t before,uint32_t value){
    if(!plan_valid(p)||before==UINT32_MAX||!ar9287_tx_reg_readable(r)||master>1)return 0;
    if(r==TXE)return master&&value==1&&!(before&QMASK);
    if(r==TXD)return master&&value<=1;
    if(master)return 0;
    if(r==TXDP(0))return value==0||value==p->desc_phys;
    uint32_t mask=0,expected=0;
    if(r>=0x1000&&r<=0x1024){
        mask=QMASK;
        if(r==0x1000&&((value&mask)==1))expected=1;
    }else switch(r){
    case 0x1040:mask=0x0fffffff;expected=15u|(1023u<<10)|(2u<<20);break;
    case 0x1080:mask=0x000fff0f;expected=1u|(1u<<8)|(1u<<14);break;
    case 0x08c0:mask=UINT32_MAX;break;
    case 0x0900:mask=0x01ffffff;break;
    case 0x10c0:mask=0x001fffff;break;
    case 0x09c0:mask=0xfff;expected=0x800;break;
    case 0x1100:mask=0x00ffd3ff;expected=0x1102;break;
    default:return 0;
    }
    return value==((before&~mask)|expected);
}
int ar9287_tx_pcu_ready(uint32_t diag,uint32_t cr,uint32_t rxdp,uint32_t filter){
    /* AR_DIAG_RX_DIS/ABORT prevent incoming ACK frames; do not
     * confuse automatic ACK generation (bit 1) with ACK reception.
     * No host receive buffer or filter is enabled in this transaction.
     * AR_CR_RXD (bit 5) is a stop command, not RXE: ath9k polls
     * bit 2 only after issuing RXD. Accept a stopped 0x20 readback. */
    return diag!=UINT32_MAX&&cr!=UINT32_MAX&&
        (diag&0x327000ffu)==0x1eu&&!(cr&4u)&&!rxdp&&!filter;
}

int ar9287_exchange_rx_ready(unsigned st,unsigned master,uint32_t base,unsigned count,
    uint32_t diag,uint32_t cr,uint32_t dp,uint32_t filter){
    if(master>1||diag==UINT32_MAX||cr==UINT32_MAX)return 0;
    if(st==AR_EX_RX_OFF)return ar9287_tx_pcu_ready(diag,cr,dp,filter);
    if(!page(base)||!count||count>63||st>AR_EX_RX_CLEARED||
       (dp&&(dp<base||dp-base>=count*64u||(dp&63u))))return 0;
    if((diag&0x327000ffu)!=(st>=AR_EX_RX_BLOCKED?0x0200003eu:0x1eu))return 0;
    if(filter!=(st<=AR_EX_RX_BLOCKED?1u:0u))return 0;
    if(st==AR_EX_RX_STAGED)return dp==base&&!(cr&4u);
    if(st<=AR_EX_RX_FILTER_OFF)return master==1;
    if(cr&4u)return 0;
    return st==AR_EX_RX_STOPPED||(!master&&!dp);
}
