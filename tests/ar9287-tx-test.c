#include "ar9287-tx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
enum fault { NONE,NOACK,TIMEOUT,GUARD_LOSS,FOREIGN_QUEUE,IMMUTABLE,NO_DONE,CONFIG_ERR,
    MASTER_REFUSAL,ISOLATE_REFUSAL,PREFLIGHT,ARENA,STALE,CONTRADICT,WR_FAIL,READ_FAIL,QUEUE_IGNORED,QUEUE_GUARD_LOSS,PROTECTED_REFUSAL,PROTECTED_LOSS };
struct model {
    uint32_t regs[0x1200/4];
    struct ar9287_tx_desc d;
    uint8_t frame[AR9287_TX_WIRE_MAX];
    unsigned master,starts,waits,isolates,syncs,fail,guard_lost,postloss_mmio,queue_writes;
};
static int guard(void *c,const struct ar9287_tx_plan *p,unsigned master)
{
    struct model *m=c; (void)p;
    if((m->fail==GUARD_LOSS&&m->waits)||(m->fail==QUEUE_GUARD_LOSS&&m->queue_writes)){m->guard_lost=1;return 0;}
    return m->fail!=PREFLIGHT && m->master==master;
}
static int arena(void *c,const struct ar9287_tx_plan *p,const struct ar9287_tx_desc *d,const uint8_t *f)
{struct model *m=c;(void)p;return m->fail!=ARENA&&d==&m->d&&f==m->frame;}
static int readreg(void *c,unsigned reg,uint32_t *v)
{struct model *m=c;assert(reg<0x1200&&!(reg&3));m->postloss_mmio+=m->guard_lost;
 if(m->fail==READ_FAIL&&reg==0x800)return 0;
 *v=m->regs[reg/4];return 1;}
static int writereg(void *c,unsigned reg,uint32_t v)
{
    struct model *m=c;assert(reg<0x1200&&!(reg&3));m->postloss_mmio+=m->guard_lost;
    if(m->fail==WR_FAIL&&reg==0x840)return 0;
    if(reg==0x840){assert(m->master&&v==1&&m->regs[0x800/4]&&m->regs[0x1000/4]==1);m->starts++;m->regs[0xa00/4]=1;}
    if(reg==0x800)assert(!m->master);
    if(reg>=0x1000||reg==0x08c0||reg==0x0900||reg==0x09c0){
        assert(!m->master);m->queue_writes++;
        if(m->fail==QUEUE_IGNORED&&reg==0x1040)return 1;
    }
    m->regs[reg/4]=v;return 1;
}
static int master(void *c,unsigned en)
{struct model *m=c;if(en&&m->fail==MASTER_REFUSAL)return 0;m->master=en;return 1;}
static int drained(void *c){return !((struct model*)c)->master;}
static int syncmem(void *c,unsigned to)
{struct model *m=c;assert(!m->master);assert(to==!m->syncs);m->syncs++;return 1;}
static int waitms(void *c)
{
    struct model *m=c;assert(m->master&&m->starts==1);m->waits++;
    if(m->fail==TIMEOUT)return 1;
    if(m->fail==FOREIGN_QUEUE)m->regs[0x840/4]|=2;
    m->regs[0x840/4]&=~1u;m->regs[0xa00/4]=0;
    m->d.status[1]=m->fail==NOACK?2:m->fail==CONFIG_ERR?0x40000:m->fail==CONTRADICT?3:1;
    m->d.status[9]=m->fail==NO_DONE?0:1;
    if(m->fail==IMMUTABLE)m->frame[4]^=1;
    return 1;
}
static int isolate(void *c)
{struct model *m=c;m->isolates++;return !m->master&&m->fail!=ISOLATE_REFUSAL;}
static struct ar9287_tx_plan plan(void)
{
    return (struct ar9287_tx_plan){.desc_phys=0x100000,.buf_phys=0x101000,
        .station={2,1,2,3,4,5},.bssid={4,6,7,8,9,10},.channel=6,.chain=1,
        .power=20,.sequence=0xabc,.airtime=90};
}
static int authorize(void *c,const struct ar9287_tx_plan *p,const uint8_t *f,unsigned n){
    struct model *m=c;(void)p;
    return n==AR9287_TX_WIRE_MAX&&f[32]==0x55&&m->fail!=PROTECTED_REFUSAL&&
           !(m->fail==PROTECTED_LOSS&&m->waits);
}
static void protected_tx(void){
    struct ar9287_tx_plan p=plan();struct ar9287_tx_desc d;
    uint8_t wire[AR9287_TX_WIRE_MAX]={0};
    wire[0]=8;wire[1]=0x41;memcpy(wire+4,p.bssid,6);memcpy(wire+10,p.station,6);
    memset(wire+16,255,6);wire[22]=0xc0;wire[23]=0xab;wire[24]=1;wire[27]=0x20;
    memset(wire+32,0x55,sizeof(wire)-32);
    assert(ar9287_tx_prepare_protected(&p,&d,wire,sizeof(wire)));
    assert((d.ctl[0]&0xfff)==sizeof(wire)+4&&d.ctl[1]==sizeof(wire)&&!d.ctl[6]);
    assert(!ar9287_tx_prepare_protected(&p,&d,wire,47));
    wire[1]=1;assert(!ar9287_tx_prepare_protected(&p,&d,wire,sizeof(wire)));wire[1]=0x41;
    wire[27]=0x60;assert(!ar9287_tx_prepare_protected(&p,&d,wire,sizeof(wire)));wire[27]=0x20;
    wire[24]=0;assert(!ar9287_tx_prepare_protected(&p,&d,wire,sizeof(wire)));wire[24]=1;
    for(unsigned i=0;i<4;i++){
        struct model m={.fail=i==1?PROTECTED_REFUSAL:i==2?IMMUTABLE:i==3?PROTECTED_LOSS:NONE};
        struct ar9287_tx_io io={&m,guard,arena,readreg,writereg,master,drained,syncmem,waitms,isolate};
        struct ar9287_tx_trace t;
        enum ar9287_tx_result r=ar9287_tx_run_protected(&p,&m.d,m.frame,&io,&t,wire,sizeof(wire),authorize);
        assert(r==(i?AR_TX_REFUSED:AR_TX_ACKED)&&!m.master&&!m.postloss_mmio);
        if(i==0)assert(!memcmp(m.frame,wire,sizeof(wire))&&t.isolated&&!t.quarantine);
        if(i==1)assert(!m.starts&&!m.syncs);
        if(i>=2)assert(t.quarantine&&m.isolates);
        if(i==3)assert(t.phase==AR_TX_WAIT&&m.waits==1);
    }
    puts("PASS: protected MPDU descriptor length, peer/key-ID/PN checks and guarded TX");
}
int main(void)
{
    struct ar9287_tx_plan p=plan(),bad;
    struct ar9287_tx_desc d;
    uint8_t f[AR9287_AUTH_BYTES];
    assert(ar9287_tx_prepare(&p,&d,f));
    assert(d.link==0&&d.data==0x101000&&d.ctl[0]==0x01140022&&d.ctl[1]==30);
    assert(d.ctl[2]==0x18000&&d.ctl[3]==0xb&&d.ctl[4]==90&&d.ctl[7]==4);
    assert(f[0]==0xb0&&f[22]==0xc0&&f[23]==0xab&&f[26]==1);
    assert(!memcmp(f+4,p.bssid,6)&&!memcmp(f+10,p.station,6)&&!memcmp(f+16,p.bssid,6));
    assert(f[24]==0&&f[25]==0&&f[27]==0&&f[28]==0&&f[29]==0);
    bad=p;bad.buf_phys=bad.desc_phys;assert(!ar9287_tx_prepare(&bad,&d,f));
    bad=p;bad.buf_phys++;assert(!ar9287_tx_prepare(&bad,&d,f));
    bad=p;bad.desc_phys=0;assert(!ar9287_tx_prepare(&bad,&d,f));
    bad=p;bad.power=64;assert(!ar9287_tx_prepare(&bad,&d,f));
    bad=p;bad.chain=0;assert(!ar9287_tx_prepare(&bad,&d,f));
    bad=p;bad.channel=14;assert(!ar9287_tx_prepare(&bad,&d,f));
    bad=p;bad.bssid[0]=255;assert(!ar9287_tx_prepare(&bad,&d,f));
    bad=p;bad.sequence=4096;assert(!ar9287_tx_prepare(&bad,&d,f));
    for(unsigned fail=NONE;fail<=QUEUE_GUARD_LOSS;fail++){
        struct model m={.fail=fail};
        struct ar9287_tx_io io={&m,guard,arena,readreg,writereg,master,drained,syncmem,waitms,isolate};
        struct ar9287_tx_trace t;
        if(fail==STALE)m.regs[0x804/4]=0x200000;
        enum ar9287_tx_result r=ar9287_tx_run(&p,&m.d,m.frame,&io,&t);
        if(fail==NONE||fail==NOACK){
            assert(r==(fail==NONE?AR_TX_ACKED:AR_TX_NO_ACK));
            assert(t.phase==AR_TX_COMPLETE&&t.isolated&&t.rf_quiet&&!t.quarantine);
            assert(m.starts==1&&m.syncs==2&&!m.regs[0x800/4]&&!m.regs[0x1000/4]);
            assert(m.regs[0x1040/4]==(15u|(1023u<<10)|(2u<<20)));
        }else{
            assert(r==AR_TX_REFUSED);
            if(fail==PREFLIGHT||fail==ARENA){assert(!m.starts&&!m.isolates&&!t.quarantine);}
            else{assert(t.quarantine&&m.isolates);
                assert(t.isolated==(fail!=ISOLATE_REFUSAL));
                assert(t.rf_quiet==(fail!=ISOLATE_REFUSAL));}
        }
        assert(!m.master&&!m.postloss_mmio);
        if(fail==TIMEOUT)assert(m.waits==AR9287_TX_POLLS&&t.phase==AR_TX_WAIT);
        if(fail==QUEUE_IGNORED||fail==QUEUE_GUARD_LOSS)assert(t.phase==AR_TX_QUEUE&&!m.starts);
        if(fail==MASTER_REFUSAL||fail==STALE||fail==PREFLIGHT||fail==ARENA||fail==WR_FAIL||fail==READ_FAIL)assert(!m.starts);
    }
    protected_tx();
    puts("AR9287 one-frame TX: descriptor, ACK/no-ACK, timeout, ownership and isolation fixtures passed");
    return 0;
}
