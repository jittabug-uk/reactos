#include "ar9287-scan.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned checksum(uint8_t *p,unsigned n){
    unsigned c=~0u;
    for(unsigned i=0;i<n;i++){
        c^=p[i];
        for(unsigned j=0;j<8;j++)c=(c&1)?(c>>1)^0xedb88320u:c>>1;
    }
    c=~c;
    for(unsigned j=0;j<4;j++)p[n+j]=(uint8_t)(c>>(8*j));
    return n+4;
}
static unsigned frame(uint8_t *p,unsigned name_len,unsigned id){
    static const uint8_t rsn[]={1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2};
    memset(p,0,AR9287_RX_BYTES);
    p[0]=0x80;memset(p+4,255,6);
    p[10]=p[16]=2;p[15]=p[21]=(uint8_t)id;
    p[32]=100;p[34]=0x11;
    unsigned n=36;p[n++]=0;p[n++]=(uint8_t)name_len;
    for(unsigned i=0;i<name_len;i++)p[n++]=(uint8_t)('A'+i%26);
    p[n++]=3;p[n++]=1;p[n++]=6;
    p[n++]=48;p[n++]=sizeof(rsn);memcpy(p+n,rsn,sizeof(rsn));n+=sizeof(rsn);
    return checksum(p,n);
}
static void beacons(void){
    uint8_t p[AR9287_RX_BYTES];struct ar9287_ap a={0};
    unsigned n=frame(p,10,1);
    assert(ar9287_beacon_parse(p,n,6,55,&a));
    assert(a.ssid_len==10&&a.rssi==55&&a.bssid[5]==1&&a.channel==6);
    assert(!memcmp(a.ssid,"ABCDEFGHIJ",10)&&a.security==(AR9287_PRIVACY|AR9287_RSN));
    struct ar9287_ap old=a;
    p[n-1]^=1;assert(!ar9287_beacon_parse(p,n,6,55,&a)&&!memcmp(&a,&old,sizeof(a)));
    n=frame(p,10,1);assert(!ar9287_beacon_parse(p,n,1,55,&a));
    p[37]=33;checksum(p,n-4);assert(!ar9287_beacon_parse(p,n,6,55,&a));
    n=frame(p,10,1);p[34]=1;checksum(p,n-4);assert(!ar9287_beacon_parse(p,n,6,55,&a));
    n=frame(p,10,1);p[0]=0x40;checksum(p,n-4);assert(!ar9287_beacon_parse(p,n,6,55,&a));
    n=frame(p,10,1);p[n-4]=0;p[n-3]=0;n=checksum(p,n-2);
    assert(!ar9287_beacon_parse(p,n,6,55,&a));
    n=frame(p,0,1);assert(ar9287_beacon_parse(p,n,6,55,&a)&&a.ssid_len==0);
    n=frame(p,32,1);assert(ar9287_beacon_parse(p,n,6,55,&a)&&a.ssid_len==32);
    assert(!ar9287_beacon_parse(p,AR9287_RX_BYTES+1,6,55,&a));
}
static void rings(void){
    struct ar9287_rx_burst b={0};
    struct ar9287_rx_desc d[8];
    uint64_t addresses[8];uint8_t frames[8][AR9287_RX_BYTES];const uint8_t *ptrs[8];
    for(unsigned i=0;i<8;i++){addresses[i]=0x210000+4096*i;ptrs[i]=frames[i];}
    memset(d,0xaa,sizeof(d));
    assert(ar9287_rx_prepare(&b,d,0x200000,addresses,8));
    for(unsigned i=0;i<8;i++){
        assert(d[i].link==(i==7?0:0x200000+64*(i+1)));
        assert(d[i].data==addresses[i]&&d[i].ctl1==AR9287_RX_BYTES&&!d[i].ctl0);
        for(unsigned j=0;j<9;j++)assert(!d[i].status[j]);
        for(unsigned j=0;j<3;j++)assert(!d[i].pad[j]);
    }
    struct ar9287_rx_burst saved=b;struct ar9287_rx_desc old[8];memcpy(old,d,sizeof(d));
    addresses[1]=0x100000000ULL;assert(!ar9287_rx_prepare(&b,d,0x200000,addresses,8));
    addresses[1]=addresses[0];assert(!ar9287_rx_prepare(&b,d,0x200000,addresses,8));
    addresses[1]=0x200000;assert(!ar9287_rx_prepare(&b,d,0x200000,addresses,8));
    addresses[1]=0x211001;assert(!ar9287_rx_prepare(&b,d,0x200000,addresses,8));
    assert(!memcmp(&b,&saved,sizeof(b))&&!memcmp(d,old,sizeof(d)));
    for(unsigned i=0;i<8;i++){
        d[i].status[1]=frame(frames[i],i==1?0:10,i<2?1:i);
        d[i].status[4]=(40+i)<<24;d[i].status[8]=3;
    }
    d[2].status[8]|=4; /* hardware error */
    d[3].status[1]|=0x1000; /* split frame; reject this and continuation */
    d[5].status[1]=AR9287_RX_BYTES+1;
    d[6].status[8]=d[7].status[8]=0;
    struct ar9287_scan_result r={0};
    assert(ar9287_rx_collect(&b,d,ptrs,6,&r));
    assert(r.count==1&&r.accepted==2&&r.dropped==4);
    assert(r.aps[0].ssid_len==10&&r.aps[0].rssi==41);
    struct ar9287_scan_result before=r;
    d[7].status[8]=3;assert(!ar9287_rx_collect(&b,d,ptrs,6,&r)); /* completion hole */
    d[7].status[8]=0;d[0].data+=4096;assert(!ar9287_rx_collect(&b,d,ptrs,6,&r));
    assert(!memcmp(&before,&r,sizeof(r)));
}
static void byte(struct ar9287_rom *r,unsigned i,unsigned v){
    unsigned shift=(i%2)*8;
    r->words[i/2]=(uint16_t)((r->words[i/2]&~(255u<<shift))|((v&255u)<<shift));
}
static void word(struct ar9287_rom *r,unsigned i,uint32_t v,unsigned n){
    for(unsigned j=0;j<n;j++)byte(r,i+j,v>>(8*(r->swapped?n-1-j:j)));
}
static void seed(struct ar9287_rom *r,unsigned swapped){
    memset(r,0,sizeof(*r));r->valid=1;r->revision=2;r->version=0xe004;r->length=727;
    r->rx_mask=r->tx_mask=3;r->regulatory[0]=0x65;r->regulatory[1]=0x1f;r->swapped=swapped;
    byte(r,6,2);word(r,20,0x1234,2);byte(r,31,1);
    word(r,96,0x11223344,4);word(r,100,0x55667788,4);word(r,104,0x99aabbcc,4);
    byte(r,120,160);byte(r,121,161);byte(r,129,2);byte(r,138,1);
    for(unsigned i=0;i<6;i++)byte(r,139+i,i+1);
    byte(r,195,112);byte(r,196,137);byte(r,197,162);
}
static void board(void){
    struct ar9287_rom r;struct ar9287_board a,b;
    seed(&r,0);assert(ar9287_board_decode(&r,&a)&&a.valid&&a.count==19);
    assert(a.rf_silent==0x1234&&a.pier[0]==112&&a.pier[2]==162&&a.noise[0]==-96);
    assert(a.settings[0].reg==0x9964&&a.settings[0].value==0x99aabbcc);
    assert(a.settings[15].reg==0x7808&&a.settings[15].delay_us==100);
    assert(a.settings[18].reg==0x78b4&&a.settings[18].value==0x80000000u);
    for(unsigned i=0;i<a.count;i++)assert((a.settings[i].value&~a.settings[i].mask)==0);
    seed(&r,1);assert(ar9287_board_decode(&r,&b)&&!memcmp(&a,&b,sizeof(a)));
    byte(&r,196,111);assert(!ar9287_board_decode(&r,&b)&&!memcmp(&a,&b,sizeof(a)));
    seed(&r,0);r.valid=0;assert(!ar9287_board_decode(&r,&b));
    unsigned n=ar9287_ini_count();struct ar9287_reg_setting s;
    assert(n>300&&ar9287_ini_setting(0,&s)&&s.reg==0x1030&&s.value==0x160);
    for(unsigned i=0;i<n;i++)assert(ar9287_ini_setting(i,&s)&&!(s.reg&3)&&s.mask==UINT32_MAX);
    assert(!ar9287_ini_setting(n,&s));
    printf("AR9287: %u upstream INI values; board plan and endian fixtures passed\n",n);
}
struct gpio_fixture { unsigned pin,reads,waits,flip,power_loss,output,level,invalid; };
static int gpio_safe(void *ctx){
    struct gpio_fixture *g=ctx;return !g->power_loss||g->waits<1;
}
static int gpio_read(void *ctx,unsigned reg,uint32_t *v){
    struct gpio_fixture *g=ctx;g->reads++;
    if(g->invalid){*v=UINT32_MAX;return 1;}
    if(reg==0x404c)*v=g->output?(3u<<(2*g->pin)):0;
    else if(reg==0x4048)*v=(g->level^(g->flip&&g->waits>0))<<(11+g->pin);
    else return 0;
    return 1;
}
static int gpio_wait(void *ctx){struct gpio_fixture *g=ctx;g->waits++;return 1;}
static void radio(void){
    struct ar9287_rom r;struct ar9287_radio_status result;
    seed(&r,0);
    struct gpio_fixture g={.pin=5,.level=1};
    struct ar9287_radio_io io={&g,gpio_safe,gpio_read,gpio_wait};
    word(&r,20,1|(5<<2),2);
    assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_ON);
    assert(result.pin==5&&!result.active_low&&g.reads==9&&g.waits==2);
    g.level=0;g.waits=0;assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_OFF);
    word(&r,20,3|(5<<2),2);g.waits=0;
    assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_ON&&result.active_low);
    g.flip=1;g.waits=0;assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_UNKNOWN);g.flip=0;
    g.power_loss=1;g.waits=0;assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_UNKNOWN);g.power_loss=0;
    g.output=1;g.waits=0;assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_UNKNOWN);g.output=0;
    g.invalid=1;assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_UNKNOWN);g.invalid=0;
    unsigned old=g.reads;word(&r,20,0,2);
    assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_UNWIRED&&g.reads==old);
    word(&r,20,0xffff,2);assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_UNKNOWN&&g.reads==old);
    seed(&r,1);word(&r,20,1|(5<<2),2);g.level=1;g.waits=0;
    assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_ON);
    r.valid=0;old=g.reads;assert(ar9287_radio_sample(&r,&io,&result)==AR_RADIO_UNKNOWN&&g.reads==old);
    puts("AR9287 RF switch: native/swapped polarity, unstable level, output pin, inaccessible device and unwired board cases passed");
}
static void survey(void){
    struct ar9287_rom r;struct ar9287_survey p;
    seed(&r,0);r.radio.state=AR_RADIO_ON;
    assert(ar9287_survey_plan(&r,&p)&&p.count==11&&p.channel[0]==1&&p.channel[10]==11);
    assert(p.mhz[0]==2412&&p.mhz[10]==2462&&p.regulatory[0]==0x65&&p.radio==AR_RADIO_ON);
    r.radio.state=AR_RADIO_OFF;assert(ar9287_survey_plan(&r,&p)&&p.radio==AR_RADIO_OFF);
    r.valid=0;assert(!ar9287_survey_plan(&r,&p)&&!p.count&&!p.board_valid);
    puts("PASS: AR9287 calibration-bounded offline survey; no regulatory authorization");
}
int main(void){beacons();rings();board();radio();survey();puts("AR9287 finite RX burst, malformed frames, FCS and beacon cache tests passed");return 0;}
