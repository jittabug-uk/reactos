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
    unsigned master,starts,waits,isolates,syncs,fail,guard_lost,postloss_mmio,queue_writes,rx_phase,rx_fail,exchange;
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
    if(reg==0x840){assert(!m->exchange||m->rx_phase==2);assert(m->master&&v==1&&m->regs[0x800/4]&&m->regs[0x1000/4]==1);m->starts++;m->regs[0xa00/4]=1;}
    if(reg==0x800)assert(!m->master);
    if(reg>=0x1000||reg==0x08c0||reg==0x0900||reg==0x09c0){
        assert(!m->master);m->queue_writes++;
        if(m->fail==QUEUE_IGNORED&&reg==0x1040)return 1;
    }
    m->regs[reg/4]=v;return 1;
}
static int master(void *c,unsigned en)
{struct model *m=c;if(en&&m->fail==MASTER_REFUSAL)return 0;
 if(en&&m->exchange)assert(m->rx_phase==1);
 m->master=en;return 1;}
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
static int handshake_authorize(void *c,const struct ar9287_tx_plan *p,const uint8_t *f,unsigned n){
    struct model *m=c;(void)p;
    return (n==56||n==153||n==131)&&
        (f[0]==0||(f[0]==8&&f[30]==0x88&&f[31]==0x8e))&&
        m->fail!=PROTECTED_REFUSAL&&!(m->fail==PROTECTED_LOSS&&m->waits);
}
static void handshake_tx(void){
    const uint8_t rsn[20]={1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
    struct ar9287_tx_plan p=plan();struct ar9287_tx_desc d;
    uint8_t assoc[56]={0},eapol[121]={0},wire[AR9287_EAPOL_WIRE_MAX];
    memcpy(assoc+4,p.bssid,6);memcpy(assoc+10,p.station,6);memcpy(assoc+16,p.bssid,6);
    assoc[22]=0xc0;assoc[23]=0xab;assoc[24]=0x11;assoc[26]=1;
    assoc[29]=1;assoc[30]='A';assoc[31]=1;assoc[32]=1;assoc[33]=12;
    assoc[34]=48;assoc[35]=20;memcpy(assoc+36,rsn,20);
    assert(ar9287_tx_prepare_assoc(&p,&d,assoc,sizeof(assoc))&&d.ctl[1]==56);
    assoc[55]=1;assert(!ar9287_tx_prepare_assoc(&p,&d,assoc,sizeof(assoc)));assoc[55]=0;
    assoc[33]=2;assert(!ar9287_tx_prepare_assoc(&p,&d,assoc,sizeof(assoc)));assoc[33]=12;
    assoc[29]=33;assert(!ar9287_tx_prepare_assoc(&p,&d,assoc,sizeof(assoc)));assoc[29]=1;
    eapol[0]=2;eapol[1]=3;eapol[3]=117;eapol[4]=2;eapol[5]=1;eapol[6]=10;
    eapol[17]=7;eapol[81]=1;eapol[98]=22;eapol[99]=48;eapol[100]=20;memcpy(eapol+101,rsn,20);
    assert(ar9287_tx_eapol(&p,eapol,121,wire)==153&&wire[0]==8&&wire[1]==1&&
        wire[24]==0xaa&&wire[30]==0x88&&wire[31]==0x8e&&!memcmp(wire+32,eapol,121));
    eapol[120]=1;assert(!ar9287_tx_eapol(&p,eapol,121,wire));eapol[120]=0;
    eapol[7]=1;assert(!ar9287_tx_eapol(&p,eapol,121,wire));eapol[7]=0;
    eapol[81]=0;assert(!ar9287_tx_eapol(&p,eapol,121,wire));eapol[81]=1;
    for(unsigned k=0;k<3;k++){
        if(k==2){eapol[3]=95;eapol[5]=3;eapol[17]=0;eapol[98]=0;}
        for(unsigned j=0;j<3;j++){
            struct model m={.fail=j==1?PROTECTED_REFUSAL:j==2?PROTECTED_LOSS:NONE};
            struct ar9287_tx_io io={&m,guard,arena,readreg,writereg,master,drained,syncmem,waitms,isolate};
            struct ar9287_tx_trace t;
            enum ar9287_tx_result r=ar9287_tx_run_handshake(&p,&m.d,m.frame,&io,&t,
                k?eapol:assoc,k==2?99:k==1?121:56,k!=0,handshake_authorize);
            assert(r==(j?AR_TX_REFUSED:AR_TX_ACKED)&&!m.master&&!m.postloss_mmio);
            if(!j)assert(t.isolated&&!t.quarantine&&m.d.ctl[1]==(k==2?131:k==1?153:56));
            else if(j==1)assert(!m.starts&&!m.syncs);
            else assert(t.quarantine&&m.isolates);
        }
    }
    puts("PASS: guarded association and M2/M4 EAPOL framing, MIC/profile refusal and isolation");
}
static void aperture(void){
    struct ar9287_tx_plan p=plan();
    assert(ar9287_tx_pcu_ready(0x1e,0,0,0));
    assert(ar9287_tx_pcu_ready(0x1e,0x20,0,0)); /* RXD stopped */
    assert(!ar9287_tx_pcu_ready(0x1e,0x24,0,0)); /* RXE still set */
    assert(!ar9287_tx_pcu_ready(0x0200003e,0,0,0)); /* passive */
    assert(!ar9287_tx_pcu_ready(0x1c,0,0,0)); /* auto ACK */
    assert(!ar9287_tx_pcu_ready(0x1a,0,0,0)); /* auto CTS */
    assert(!ar9287_tx_pcu_ready(0x5e,0,0,0)); /* loopback */
    assert(!ar9287_tx_pcu_ready(0x1000001e,0,0,0)); /* force CCA */
    assert(!ar9287_tx_pcu_ready(0x1e,4,0,0));
    assert(!ar9287_tx_pcu_ready(0x1e,0,0x100000,0));
    assert(!ar9287_tx_pcu_ready(0x1e,0,0,0x14));
    assert(!ar9287_tx_pcu_ready(UINT32_MAX,0,0,0));
    assert(ar9287_tx_reg_writable(&p,0,0x800,0,p.desc_phys));
    assert(!ar9287_tx_reg_writable(&p,0,0x800,0,p.buf_phys));
    assert(!ar9287_tx_reg_writable(&p,0,0x804,0,p.desc_phys));
    assert(!ar9287_tx_reg_writable(&p,1,0x800,0,0));
    assert(ar9287_tx_reg_writable(&p,1,0x840,0,1));
    assert(!ar9287_tx_reg_writable(&p,0,0x840,0,1));
    assert(!ar9287_tx_reg_writable(&p,1,0x840,0,3));
    assert(!ar9287_tx_reg_writable(&p,1,0x840,1,1));
    assert(ar9287_tx_reg_writable(&p,1,0x880,0,1));
    assert(ar9287_tx_reg_writable(&p,1,0x880,1,0));
    assert(!ar9287_tx_reg_writable(&p,1,0x880,0,2));
    assert(ar9287_tx_reg_writable(&p,0,0x1000,0x80000000,0x80000001));
    assert(!ar9287_tx_reg_writable(&p,0,0x1000,0x80000000,1));
    assert(!ar9287_tx_reg_writable(&p,0,0x1004,0,1));
    assert(ar9287_tx_reg_writable(&p,0,0x1004,1,0));
    assert(!ar9287_tx_reg_writable(&p,1,0x1000,1,0));
    assert(!ar9287_tx_reg_readable(0x981c));
    assert(!ar9287_tx_reg_readable(0x801));
    assert(!ar9287_tx_reg_writable(&p,0,0x1040,UINT32_MAX,0));
    puts("PASS: physical TX register aperture and PCU ACK/auto-response gates");
}
static int ex_stage(void *c){struct model *m=c;assert(!m->master&&!m->starts&&m->syncs==1);
    m->rx_phase=1;return m->rx_fail!=1;}
static int ex_start(void *c){struct model *m=c;assert(m->master&&!m->starts&&m->rx_phase==1);
    m->rx_phase=2;return m->rx_fail!=2;}
static int ex_stop(void *c){struct model *m=c;assert(m->master&&m->starts==1&&m->rx_phase==2&&
    !m->regs[0x840/4]&&!m->regs[0xa00/4]);m->rx_phase=3;return m->rx_fail!=3;}
static int ex_collect(void *c){struct model *m=c;assert(!m->master&&m->rx_phase==3&&m->syncs==2&&
    !m->regs[0x800/4]);m->rx_phase=4;return m->rx_fail!=4;}
static void exchange(void){
    struct ar9287_tx_plan p=plan();
    const struct ar9287_tx_rx_io rx={ex_stage,ex_start,ex_stop,ex_collect};
    for(unsigned i=0;i<6;i++){
        struct model m={.rx_fail=i,.exchange=1,.fail=i==5?GUARD_LOSS:NONE};
        const struct ar9287_tx_io io={&m,guard,arena,readreg,writereg,master,drained,syncmem,waitms,isolate};
        struct ar9287_tx_trace t;
        assert(ar9287_tx_run_exchange(&p,&m.d,m.frame,&io,&rx,&t)==(i?AR_TX_REFUSED:AR_TX_ACKED));
        assert(!m.master&&!m.postloss_mmio&&t.isolated&&t.rf_quiet);
        if(!i)assert(m.rx_phase==4&&t.phase==AR_TX_COMPLETE&&!t.quarantine);
        else assert(t.quarantine&&m.rx_phase==(i==5?2:i));
        if(i==1||i==2)assert(!m.starts);
    }
    uint32_t base=0x102000;
    assert(ar9287_exchange_rx_ready(AR_EX_RX_STAGED,0,base,63,0x1e,0,base,1));
    assert(ar9287_exchange_rx_ready(AR_EX_RX_RUNNING,1,base,63,0x1e,4,base+64,1));
    assert(!ar9287_exchange_rx_ready(AR_EX_RX_RUNNING,0,base,63,0x1e,4,base,1));
    assert(!ar9287_exchange_rx_ready(AR_EX_RX_RUNNING,1,base,63,0x1c,4,base,1));
    assert(!ar9287_exchange_rx_ready(AR_EX_RX_RUNNING,1,base,63,0x1e,4,base-64,1));
    assert(!ar9287_exchange_rx_ready(AR_EX_RX_RUNNING,1,base,63,0x1e,4,base+63*64,1));
    assert(!ar9287_exchange_rx_ready(AR_EX_RX_RUNNING,1,base,63,0x1e,4,base,0x15));
    assert(ar9287_exchange_rx_ready(AR_EX_RX_BLOCKED,1,base,63,0x0200003e,4,base,1));
    assert(!ar9287_exchange_rx_ready(AR_EX_RX_STOPPED,0,base,63,0x0200003e,4,base,0));
    assert(ar9287_exchange_rx_ready(AR_EX_RX_STOPPED,0,base,63,0x0200003e,0x20,base,0));
    assert(ar9287_exchange_rx_ready(AR_EX_RX_CLEARED,0,base,63,0x0200003e,0x20,0,0));
    assert(!ar9287_exchange_rx_ready(AR_EX_RX_CLEARED,0,base,63,0x0200003e,0x20,base,0));
    puts("PASS: concurrent auth RX before TX, stop before BME removal, isolated collection, foreign pointer and transition faults");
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
    aperture();protected_tx();handshake_tx();exchange();
    puts("AR9287 one-frame TX: descriptor, ACK/no-ACK, timeout, ownership and isolation fixtures passed");
    return 0;
}
