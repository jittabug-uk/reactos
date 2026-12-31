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
    assert(!memcmp(a.ssid,"ABCDEFGHIJ",10)&&a.security==(AR9287_PRIVACY|AR9287_RSN)&&a.wpa2_psk_ccmp);
    /* Enterprise AKM stays a valid RSN advertisement, not PSK. */
    p[n-5]=1;checksum(p,n-4);assert(ar9287_beacon_parse(p,n,6,55,&a)&&!a.wpa2_psk_ccmp);
    n=frame(p,10,1);assert(ar9287_beacon_parse(p,n,6,55,&a)&&a.wpa2_psk_ccmp);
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
static void handshake_rx(void){
    struct ar9287_rx_burst b;struct ar9287_rx_desc d[2];
    uint8_t p[2][AR9287_RX_BYTES]={0},out[1024];
    const uint8_t *buf[]={p[0],p[1]};const uint64_t addr[]={0x201000,0x202000};
    const uint8_t sta[]={2,1,2,3,4,5},ap[]={2,0,0,0,0,1};
    struct ar9287_rx_trace t={.phase=AR_RX_DONE,.isolated=1,.stopped=1};
    assert(ar9287_rx_prepare(&b,d,0x200000,addr,2));
    unsigned n=frame(p[0],4,1);
    d[0].status[1]=n;d[0].status[8]=3;
    assert(ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,AR_RX_BEACON,out,sizeof(out))==(int)n&&!memcmp(out,p[0],n));
    for(unsigned kind=AR_RX_AUTH;kind<=AR_RX_EAPOL;kind++){
        memset(p[0],0,sizeof(p[0]));p[0][0]=kind==AR_RX_AUTH?0xb0:kind==AR_RX_ASSOC?0x10:8;
        memcpy(p[0]+4,sta,6);memcpy(p[0]+10,ap,6);memcpy(p[0]+16,ap,6);
        n=30;
        if(kind==AR_RX_EAPOL){
            p[0][1]=2;memcpy(p[0]+24,(uint8_t[]){0xaa,0xaa,3,0,0,0,0x88,0x8e},8);
            p[0][32]=2;p[0][33]=3;p[0][35]=95;n=131;
        }
        n=checksum(p[0],n);d[0].status[1]=n;
        assert(ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,kind,out,sizeof(out))==(int)n&&!memcmp(out,p[0],n));
        assert(!ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,kind,out,n-1));
        p[0][n-1]^=1;assert(!ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,kind,out,sizeof(out)));p[0][n-1]^=1;
        p[0][10]^=2;checksum(p[0],n-4);
        assert(!ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,kind,out,sizeof(out)));
        p[0][10]^=2;checksum(p[0],n-4);
        d[0].status[8]|=4;assert(!ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,kind,out,sizeof(out)));d[0].status[8]=3;
        d[0].status[1]|=0x1000;assert(!ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,kind,out,sizeof(out)));d[0].status[1]=n;
        t.quarantine=1;assert(ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,kind,out,sizeof(out))==-1);t.quarantine=0;
        d[1].data+=4;assert(ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,kind,out,sizeof(out))==-1);d[1].data-=4;
    }
    p[0][35]--;checksum(p[0],n-4);
    assert(!ar9287_rx_copy_handshake(&b,d,buf,&t,0,sta,ap,AR_RX_EAPOL,out,sizeof(out)));
    puts("PASS: FCS-bearing auth, association, beacon and EAPOL RX descriptor extraction; no live RF");
}
static void auth_response(void){
    struct ar9287_rx_burst b;struct ar9287_rx_desc d[2];
    uint8_t p[2][AR9287_RX_BYTES]={0};const uint8_t *buf[]={p[0],p[1]};
    const uint64_t addr[]={0x201000,0x202000};
    const uint8_t sta[]={2,1,2,3,4,5},ap[]={2,0,0,0,0,1};
    struct ar9287_rx_trace t={.phase=AR_RX_DONE,.isolated=1,.stopped=1};
    unsigned status=0xdead;
    assert(ar9287_rx_prepare(&b,d,0x200000,addr,2));
    assert(!ar9287_rx_auth_status(&b,d,buf,&t,sta,ap,&status)&&status==0xdead);
    for(unsigned i=0;i<2;i++){
        p[i][0]=0xb0;memcpy(p[i]+4,sta,6);memcpy(p[i]+10,ap,6);memcpy(p[i]+16,ap,6);
        p[i][26]=2;d[i].status[1]=checksum(p[i],30);d[i].status[8]=3;
    }
    assert(ar9287_rx_auth_status(&b,d,buf,&t,sta,ap,&status)==1&&status==0);
    p[1][28]=13;checksum(p[1],30);
    assert(ar9287_rx_auth_status(&b,d,buf,&t,sta,ap,&status)==-1&&status==0);
    p[0][28]=13;checksum(p[0],30);
    assert(ar9287_rx_auth_status(&b,d,buf,&t,sta,ap,&status)==1&&status==13);
    p[0][26]=1;checksum(p[0],30);p[1][33]^=1;
    assert(!ar9287_rx_auth_status(&b,d,buf,&t,sta,ap,&status)&&status==13);
    t.stopped=0;assert(ar9287_rx_auth_status(&b,d,buf,&t,sta,ap,&status)==-1);
    t.stopped=1;d[1].data+=4;assert(ar9287_rx_auth_status(&b,d,buf,&t,sta,ap,&status)==-1);
    puts("PASS: exact peer open-system authentication response, FCS, transaction, nonzero status and conflicting replies");
}
static void fresh_beacon(void){
    struct ar9287_rx_burst b;struct ar9287_rx_desc d[3];
    uint8_t p[3][AR9287_RX_BYTES]={0},out[WPA2_JOIN_FRAME_MAX];
    const uint8_t *buf[]={p[0],p[1],p[2]};const uint64_t addr[]={0x201000,0x202000,0x203000};
    struct ar9287_phy_trace pt={.phase=AR_PHY_DONE,.rf_released=1,.isolated=1,.phy_inactive=1,.rx_verified=1};
    struct ar9287_rx_trace rt={.phase=AR_RX_DONE,.isolated=1,.stopped=1};
    struct ar9287_phy_result cal={.channel={.channel=6,.mhz=2437},.agc_done=1,.nf_done=1,.iq_factory=1};
    struct wpa2_join_peer peer={.ap={2,0,0,0,0,1},.station={2,1,2,3,4,5},
        .ssid={'A','B','C','D'},.ssid_len=4,.channel=6};
    assert(ar9287_rx_prepare(&b,d,0x200000,addr,3));
    for(unsigned i=0;i<3;i++){
        unsigned n=frame(p[i],i==0?3:4,i==1?2:1)-4;
        /* Basic OFDM 6 Mbps required by the actual join parser. */
        p[i][n++]=1;p[i][n++]=1;p[i][n++]=0x8c;
        d[i].status[1]=checksum(p[i],n);d[i].status[8]=3;
    }
    unsigned n=d[2].status[1];assert(wpa2_join_beacon_valid(&peer,p[2],n));
    assert(ar9287_rx_select_beacon(&b,d,buf,&pt,&rt,&cal,&peer,out,sizeof(out))==(int)n&&!memcmp(out,p[2],n));
    p[2][n-1]^=1;
    assert(!ar9287_rx_select_beacon(&b,d,buf,&pt,&rt,&cal,&peer,out,sizeof(out))&&!memcmp(out,(uint8_t[sizeof(out)]){0},sizeof(out)));
    p[2][n-1]^=1;
    pt.phy_inactive=0;assert(ar9287_rx_select_beacon(&b,d,buf,&pt,&rt,&cal,&peer,out,sizeof(out))==-1);pt.phy_inactive=1;
    rt.stopped=0;assert(ar9287_rx_select_beacon(&b,d,buf,&pt,&rt,&cal,&peer,out,sizeof(out))==-1);rt.stopped=1;
    cal.channel.channel=1;assert(ar9287_rx_select_beacon(&b,d,buf,&pt,&rt,&cal,&peer,out,sizeof(out))==-1);cal.channel.channel=6;
    d[1].status[8]=0;assert(ar9287_rx_select_beacon(&b,d,buf,&pt,&rt,&cal,&peer,out,sizeof(out))==-1);d[1].status[8]=3;
    d[1].data+=4;assert(ar9287_rx_select_beacon(&b,d,buf,&pt,&rt,&cal,&peer,out,sizeof(out))==-1);d[1].data-=4;
    d[1].status[1]|=0x1000;assert(!ar9287_rx_select_beacon(&b,d,buf,&pt,&rt,&cal,&peer,out,sizeof(out)));
    puts("PASS: fresh selected WPA2 beacon, exact join profile, FCS, peer, channel, RX/PHY shutdown and arena integrity");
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
    /* Invalid combined RSSI must not hide an AP or replace a valid value. */
    d[0].data=addresses[0];d[1].status[4]=128u<<24;
    struct ar9287_scan_result valid={0};
    assert(ar9287_rx_collect(&b,d,ptrs,6,&valid)&&valid.count==1&&valid.aps[0].rssi==40&&!valid.saturated);
    d[0].status[4]=255u<<24;d[1].status[4]=41u<<24;
    valid=(struct ar9287_scan_result){0};
    assert(ar9287_rx_collect(&b,d,ptrs,6,&valid)&&valid.count==1&&valid.aps[0].rssi==41);
    d[6].status[8]=d[7].status[8]=3;
    valid=(struct ar9287_scan_result){0};
    assert(ar9287_rx_collect(&b,d,ptrs,6,&valid)&&valid.saturated==1);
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
    byte(r,124,0xfc);byte(r,125,2);byte(r,126,0xfe);byte(r,127,3);
    for(unsigned i=0;i<6;i++)byte(r,139+i,i+1);
    byte(r,195,112);byte(r,196,137);byte(r,197,162);
}
static void ofdm_power(void){
    for(unsigned swapped=0;swapped<2;swapped++){
        struct ar9287_rom r;seed(&r,swapped);
        /* Synthetic EEPROM arrays, not a claim about Acer board data. */
        for(unsigned i=0;i<3;i++){
            byte(&r,453+5*i,112+30*i);
            for(unsigned j=1;j<5;j++)byte(&r,453+5*i+j,40-5*i);
        }
        byte(&r,108,3);byte(&r,109,0xfe);
        byte(&r,522,0x32);byte(&r,523,0x32);
        for(unsigned i=0;i<2;i++){
            unsigned at=534+16*i;
            byte(&r,at,112);byte(&r,at+1,0x40|(i?30:36));
            byte(&r,at+2,172);byte(&r,at+3,i?28:34);
            byte(&r,at+4,255);byte(&r,at+6,255);
            /* Poison unused two-chain row; must never access it. */
            for(unsigned j=8;j<16;j++)byte(&r,at+j,255);
        }
        struct ar9287_ofdm_ceiling p;
        assert(ar9287_ofdm_ceiling(&r,1,1,0x30,40,&p));
        assert(p.mhz==2412&&p.target_half_dbm==40&&p.edge_half_dbm==30&&
            p.conducted_limit_half_dbm==34&&p.ceiling_half_dbm==30&&p.ctl_index==0x32);
        assert(ar9287_ofdm_ceiling(&r,6,1,0x30,32,&p)&&p.target_half_dbm==35&&
            p.ceiling_half_dbm==26);
        assert(ar9287_ofdm_ceiling(&r,13,2,0x30,40,&p)&&p.edge_half_dbm==28&&
            p.target_half_dbm==30&&p.conducted_limit_half_dbm==40&&p.ceiling_half_dbm==28);
        struct ar9287_ofdm_ceiling old=p;
        assert(!ar9287_ofdm_ceiling(&r,14,1,0x30,40,&p));
        assert(!ar9287_ofdm_ceiling(&r,1,3,0x30,40,&p));
        assert(!ar9287_ofdm_ceiling(&r,12,1,0xe0,40,&p));
        assert(!ar9287_ofdm_ceiling(&r,1,1,0x10,40,&p));
        assert(!ar9287_ofdm_ceiling(&r,1,1,0x30,6,&p));
        assert(!memcmp(&old,&p,sizeof(p)));
        /* World uses all matching groups for this mode, including a
         * generic row. Never treat a missing mode as unrestricted. */
        byte(&r,523,0x12);
        assert(ar9287_ofdm_ceiling(&r,1,1,0xe0,40,&p)&&p.edge_half_dbm==30&&p.ctl_index==0xe2);
        assert(ar9287_ofdm_ceiling(&r,1,1,0x30,40,&p)&&p.edge_half_dbm==36);
        byte(&r,523,0xe2);
        assert(ar9287_ofdm_ceiling(&r,1,1,0xe0,40,&p)&&p.edge_half_dbm==30);
        /* A valid row whose first edge is later is neutral, but all
         * rows lacking a bound must still refuse rather than use 63. */
        byte(&r,550,137);
        assert(ar9287_ofdm_ceiling(&r,1,1,0xe0,40,&p)&&p.edge_half_dbm==36);
        byte(&r,534,137);
        assert(!ar9287_ofdm_ceiling(&r,1,1,0xe0,40,&p));
        byte(&r,534,112);byte(&r,550,112);byte(&r,523,0x32);
        byte(&r,551,30); /* remove edge coverage in second CTL */
        assert(!ar9287_ofdm_ceiling(&r,6,1,0x30,40,&p));
        byte(&r,551,0x40|30);byte(&r,463,142); /* duplicate target pier */
        assert(!ar9287_ofdm_ceiling(&r,6,1,0x30,40,&p));
        byte(&r,463,172);byte(&r,524,0);byte(&r,525,0x32);
        assert(!ar9287_ofdm_ceiling(&r,1,1,0x30,40,&p));
    }
    puts("PASS: AR9287 single-chain OFDM target/CTL/EIRP ceilings; no TX authorization");
}
static void ofdm_table(void){
    for(unsigned swapped=0;swapped<2;swapped++){
        struct ar9287_rom r;seed(&r,swapped);
        byte(&r,32,251);byte(&r,122,3);
        byte(&r,197,172);
        for(unsigned c=0;c<2;c++)for(unsigned i=0;i<3;i++){
            byte(&r,198+120*c+40*i,30);byte(&r,208+120*c+40*i,100);
        }
        for(unsigned i=0;i<3;i++){
            byte(&r,453+5*i,112+30*i);
            for(unsigned j=0;j<4;j++)byte(&r,454+5*i+j,36-4*j-2*i);
        }
        byte(&r,522,0x32);
        byte(&r,534,112);byte(&r,535,0x40|34);
        byte(&r,536,172);byte(&r,537,30);
        byte(&r,538,255);byte(&r,540,255);
        struct ar9287_ofdm_table p;
        assert(ar9287_ofdm_table(&r,1,1,0x30,40,&p));
        assert(p.rate1==0x2c2c2c2c&&p.rate2==0x22262a2c&&p.ceiling[0]==34&&p.ceiling[3]==24);
        assert(ar9287_ofdm_table(&r,7,2,0x30,28,&p));
        assert(p.rate1==0x26262626&&p.rate2==0x20242626);
        struct ar9287_ofdm_table old=p;
        byte(&r,32,0);assert(!ar9287_ofdm_table(&r,1,1,0x30,40,&p)&&!memcmp(&old,&p,sizeof(p)));
        byte(&r,32,251);byte(&r,457,64);
        assert(!ar9287_ofdm_table(&r,1,1,0x30,40,&p));
        byte(&r,457,24);byte(&r,454,63);byte(&r,535,63);
        assert(!ar9287_ofdm_table(&r,1,1,0x30,63,&p));
    }
    puts("PASS: AR9287 OFDM RATE1/RATE2 distinct fields, offset, limits and failures");
}
static void olpc_reference(void){
    for(unsigned swapped=0;swapped<2;swapped++){
        struct ar9287_rom r;seed(&r,swapped);
        byte(&r,32,251);byte(&r,33,9);byte(&r,34,253);byte(&r,122,3);
        byte(&r,197,172);
        for(unsigned chain=0;chain<2;chain++)for(unsigned i=0;i<3;i++){
            byte(&r,198+120*chain+40*i,30+chain*4+i*3);
            byte(&r,208+120*chain+40*i,100+chain*10+i);
        }
        struct ar9287_olpc_reference p;
        assert(ar9287_olpc_reference(&r,1,1,&p)&&p.reference_half_dbm==30&&p.initial_pdadc==100);
        assert(ar9287_olpc_reference(&r,6,2,&p)&&p.reference_half_dbm==37&&p.xpd_mask==3);
        assert(ar9287_olpc_reference(&r,7,2,&p)&&p.reference_half_dbm==38&&p.table_offset_db==-5&&
            p.temp_slope==9&&p.pal_slope==-3);
        struct ar9287_olpc_reference old=p;
        byte(&r,197,162);assert(!ar9287_olpc_reference(&r,13,2,&p));
        byte(&r,197,172);byte(&r,328,255);
        assert(!ar9287_olpc_reference(&r,1,2,&p)&&!memcmp(&p,&old,sizeof(p)));
        byte(&r,328,110);byte(&r,32,0);
        assert(!ar9287_olpc_reference(&r,1,2,&p));
        byte(&r,32,251);byte(&r,31,0);
        assert(!ar9287_olpc_reference(&r,1,2,&p));
    }
    puts("PASS: AR9287 factory open-loop references, detector bytes, chain offsets and refusal fixtures");
}
struct ini_mock {
    uint32_t regs[0xe000/4];
    unsigned writes,flushes,delays,analog_delays,isolates,lose_at,ignore_reg;
    unsigned pending_analog,bad,fail_delay;
};
static int ini_mock_safe(void *v){
    struct ini_mock *m=v;
    return !m->bad&&(!m->lose_at||m->writes<m->lose_at);
}
static int ini_mock_read(void *v,unsigned r,uint32_t *out){
    struct ini_mock *m=v;
    assert(ini_mock_safe(m)&&r<0xe000&&!(r&3));
    *out=m->regs[r/4];return 1;
}
static int ini_mock_write(void *v,unsigned r,uint32_t w){
    struct ini_mock *m=v;
    assert(ini_mock_safe(m)&&r<0xe000&&!(r&3)&&!m->pending_analog);
    assert(r!=0x4060&&r!=0x4064);
    /* No intermediate writes are permitted to activate RF, DMA or IRQ. */
    if(r==0x981c||r==0x000c||r==0x8240||r==0x832c||
       r==0x402c||r==0x4030||r==0x4034||r==0x403c)assert(!w);
    if(r==0x8048)assert((w&0x027000ff)==0x0200003e);
    if(r==0x9860)assert(!(w&0x10003));
    if(r>=0x7800&&r<=0x78b4)m->pending_analog=1;
    m->writes++;
    if(r!=m->ignore_reg)m->regs[r/4]=w;
    return 1;
}
static int ini_mock_flush(void *v){
    struct ini_mock *m=v;assert(ini_mock_safe(m));m->flushes++;return 1;
}
static int ini_mock_delay(void *v,unsigned us){
    struct ini_mock *m=v;assert(ini_mock_safe(m)&&us);
    if(m->pending_analog){assert(us>=100);m->analog_delays++;m->pending_analog=0;}
    m->delays++;return !m->fail_delay;
}
static int ini_mock_isolate(void *v){
    struct ini_mock *m=v;m->isolates++;return 1;
}
static void ini_mock_seed(struct ini_mock *m){
    memset(m,0,sizeof(*m));m->ignore_reg=0xffff;
    m->regs[0x4020/4]=0x001812ff;m->regs[0x7044/4]=2;
    m->regs[0x7014/4]=0x142c;
}
static void olpc_stage(void){
    struct ar9287_rom r;struct ini_mock m;struct ar9287_ini_trace t;
    struct ar9287_ini_io o={&m,ini_mock_safe,ini_mock_read,ini_mock_write,
        ini_mock_flush,ini_mock_delay,ini_mock_isolate};
    for(unsigned swapped=0;swapped<2;swapped++){
        seed(&r,swapped);
        byte(&r,32,251);byte(&r,33,9);byte(&r,122,3);byte(&r,197,172);
        for(unsigned c=0;c<2;c++)for(unsigned i=0;i<3;i++){
            byte(&r,198+120*c+40*i,30+c*4+i*3);
            byte(&r,208+120*c+40*i,100+c*10+i);
        }
        ini_mock_seed(&m);m.regs[0x8048/4]=0x0200003e;
        m.regs[0xa258/4]=0x80400001;
        assert(ar9287_olpc_stage(&r,1,&o,&t)&&t.writes==5&&t.isolated&&!t.quarantine);
        assert(m.regs[0xa258/4]==0x80414001&&m.regs[0xa270/4]==0x03000000&&
            m.regs[0xb270/4]==0x03000000&&m.regs[0xa398/4]==30u<<16&&
            m.regs[0xb398/4]==34u<<16);
        for(unsigned i=1;i<=5;i++){
            ini_mock_seed(&m);m.regs[0x8048/4]=0x0200003e;m.lose_at=i;
            assert(!ar9287_olpc_stage(&r,1,&o,&t)&&m.writes==i&&t.isolated&&t.quarantine);
        }
        ini_mock_seed(&m);m.regs[0x8048/4]=0x0200003e;m.ignore_reg=0xb398;
        assert(!ar9287_olpc_stage(&r,1,&o,&t)&&t.reg==0xb398&&t.quarantine);
        ini_mock_seed(&m);m.regs[0x8048/4]=0x0200003e;m.regs[0x981c/4]=1;
        assert(!ar9287_olpc_stage(&r,1,&o,&t)&&!m.writes&&t.reg==0x981c);
        /* Table staging refuses absent OLPC, active PHY or a failed
         * masked readback. Reserved bits are preserved. */
        for(unsigned i=0;i<3;i++){
            byte(&r,453+5*i,112+30*i);
            for(unsigned j=0;j<4;j++)byte(&r,454+5*i+j,36-4*j);
        }
        byte(&r,522,0x32);byte(&r,534,112);byte(&r,535,0x40|34);
        byte(&r,536,172);byte(&r,537,30);byte(&r,538,255);byte(&r,540,255);
        ini_mock_seed(&m);m.regs[0x8048/4]=0x0200003e;
        assert(!ar9287_ofdm_stage(&r,1,1,0x30,40,&o,&t)&&!m.writes);
        assert(ar9287_olpc_stage(&r,1,&o,&t));
        m.regs[0x9934/4]=0xc0c0c0c0;m.regs[0x9938/4]=0x80808080;
        assert(ar9287_ofdm_stage(&r,1,1,0x30,40,&o,&t)&&t.writes==2&&t.isolated);
        assert(m.regs[0x9934/4]==0xecececec&&m.regs[0x9938/4]==0xa2a6aaac);
        for(unsigned i=1;i<=2;i++){
            m.lose_at=m.writes+i;
            assert(!ar9287_ofdm_stage(&r,1,1,0x30,40,&o,&t)&&t.writes==i&&t.quarantine);
            m.lose_at=0;
        }
        m.regs[0x9938/4]=0;m.ignore_reg=0x9938;
        assert(!ar9287_ofdm_stage(&r,1,1,0x30,40,&o,&t)&&t.reg==0x9938&&t.quarantine);
        struct ar9287_olpc_reference p;
        assert(ar9287_olpc_reference(&r,1,1,&p));
        uint32_t v=0;
        assert(ar9287_olpc_temp(&p,(109u<<1)|1,1,&v)&&v==4u<<10);
        assert(ar9287_olpc_temp(&p,(91u<<1)|1,1,&v)&&v==60u<<10);
        assert(!ar9287_olpc_temp(&p,(109u<<1),1,&v)&&v==60u<<10);
        assert(!ar9287_olpc_temp(&p,(109u<<1)|1,0,&v));
        assert(!ar9287_olpc_temp(&p,(200u<<1)|1,1,&v));
        assert(!ar9287_olpc_temp(&p,UINT32_MAX,1,&v));
        assert(ar9287_olpc_after_tx(&p,0,219,1,1,&v)&&v==4u<<10);
        assert(ar9287_olpc_after_tx(&p,219,183,1,1,&v)&&v==60u<<10);
        assert(!ar9287_olpc_after_tx(&p,219,219|0x10000,1,1,&v));
        assert(!ar9287_olpc_after_tx(&p,0,219,0,1,&v));
        assert(!ar9287_olpc_after_tx(&p,0,219,1,0,&v));
        assert(!ar9287_olpc_after_tx(&p,UINT32_MAX,219,1,1,&v));
        assert(!ar9287_olpc_after_tx(&p,0,UINT32_MAX,1,1,&v));
        assert(!ar9287_olpc_after_tx(&p,0,218,1,1,&v));
        assert(v==60u<<10);
    }
    puts("PASS: inactive OLPC gain/reference staging, guard loss and signed temperature fields");
}
static void ht20_power(void){
    static const unsigned regs[6]={0x9934,0x9938,0xa234,0xa238,0xa38c,0xa390};
    static const uint32_t expected[6]={0x2c2c2c2c,0x22262a2c,0x29292c2a,
        0x23232626,0x21232527,0x191b1d1f};
    struct ar9287_rom r;struct ini_mock m;struct ar9287_ini_trace t;
    struct ar9287_ini_io o={&m,ini_mock_safe,ini_mock_read,ini_mock_write,
        ini_mock_flush,ini_mock_delay,ini_mock_isolate};
    for(unsigned swapped=0;swapped<2;swapped++){
        seed(&r,swapped);byte(&r,32,251);byte(&r,33,9);byte(&r,122,3);byte(&r,197,172);
        for(unsigned c=0;c<2;c++)for(unsigned i=0;i<3;i++){
            byte(&r,198+120*c+40*i,30);byte(&r,208+120*c+40*i,100);
        }
        for(unsigned i=0;i<3;i++){
            byte(&r,438+5*i,112+30*i);byte(&r,453+5*i,112+30*i);
            for(unsigned j=0;j<4;j++){
                byte(&r,439+5*i+j,34-3*j);byte(&r,454+5*i+j,36-4*j);
            }
            byte(&r,468+9*i,112+30*i);
            for(unsigned j=0;j<8;j++)byte(&r,469+9*i+j,29-2*j);
        }
        for(unsigned i=0;i<3;i++){
            static const unsigned modes[3]={1,2,5},edge[3]={32,34,30};
            unsigned at=534+16*i;
            byte(&r,522+i,0x30|modes[i]);byte(&r,at,112);
            byte(&r,at+1,0x40|edge[i]);byte(&r,at+2,172);
            byte(&r,at+3,edge[i]);byte(&r,at+4,255);byte(&r,at+6,255);
            for(unsigned j=8;j<16;j++)byte(&r,at+j,255);
        }
        struct ar9287_first_tx_power first;
        assert(!ar9287_first_tx_power(&r,1,0,&first));
        assert(!ar9287_first_tx_power(&r,12,1,&first));
        assert(ar9287_first_tx_power(&r,1,1,&first)&&first.count==12&&first.chain==1&&first.power==30);
        assert(first.settings[2].reg==0xa398&&first.settings[2].mask==0x00fffc00&&
            first.settings[2].value==30u<<16);
        assert(first.settings[11].reg==0x993c&&first.settings[11].value==0x5e);
        /* Physical report: Acer domain 0x65, channel 1. The exact raw
         * factory rows are not known; these synthetic world CTLs model
         * non-ETSI EEPROMs rather than fabricating hardware data. */
        struct ar9287_first_tx_power world;
        byte(&r,522,0x11);byte(&r,523,0x12);byte(&r,524,0x15);
        assert(ar9287_first_tx_check(&r,1,1,&world)==AR_FIRST_OK&&world.power==30);
        assert(!ar9287_ht20_power_table(&r,1,1,0x30,20,&(struct ar9287_ht20_power_table){0}));
        byte(&r,525,0xe2);byte(&r,582,112);byte(&r,583,0x40|16);
        byte(&r,584,172);byte(&r,585,16);byte(&r,586,255);byte(&r,588,255);
        assert(ar9287_first_tx_check(&r,1,1,&world)==AR_FIRST_OK&&world.power==26);
        byte(&r,583,0);assert(ar9287_first_tx_check(&r,1,1,&world)==AR_FIRST_CTL_OFDM);
        byte(&r,583,0x40|16);byte(&r,525,0);
        byte(&r,524,0);assert(ar9287_first_tx_check(&r,1,1,&world)==AR_FIRST_CTL_HT20);
        byte(&r,524,0x15);byte(&r,522,0x13);
        assert(ar9287_first_tx_check(&r,1,1,&world)==AR_FIRST_CTL_CCK);
        byte(&r,522,0x11);byte(&r,523,0x13);
        assert(ar9287_first_tx_check(&r,1,1,&world)==AR_FIRST_CTL_OFDM);
        byte(&r,523,0x12);byte(&r,33,0);
        assert(ar9287_first_tx_check(&r,1,1,&world)==AR_FIRST_TEMP);
        byte(&r,33,9);byte(&r,208,0);
        assert(ar9287_first_tx_check(&r,1,1,&world)==AR_FIRST_OLPC0);
        byte(&r,208,100);
        r.regulatory[1]=0;assert(ar9287_first_tx_check(&r,1,1,&world)==AR_FIRST_REGION);
        r.regulatory[1]=0x1f;
        byte(&r,522,0x31);byte(&r,523,0x32);byte(&r,524,0x35);
        assert(!ar9287_first_tx_write_allowed(&first,0x832c,0,1));
        assert(!ar9287_first_tx_write_allowed(&first,0x993c,0,0x7f));
        ini_mock_seed(&m);m.regs[0x8048/4]=0x0200003e;m.regs[0xa398/4]=0x8000fc00;
        assert(ar9287_first_tx_stage(&first,&o,&t)&&t.writes==12&&t.isolated);
        assert(m.regs[0xa398/4]==0x801e0000&&m.regs[0x993c/4]==0x5e);
        for(unsigned fail=1;fail<=12;fail++){
            ini_mock_seed(&m);m.regs[0x8048/4]=0x0200003e;m.lose_at=fail;
            assert(!ar9287_first_tx_stage(&first,&o,&t)&&t.quarantine&&t.isolated);
        }
        ini_mock_seed(&m);m.regs[0x8048/4]=0x0200003e;m.ignore_reg=0x993c;
        assert(!ar9287_first_tx_stage(&first,&o,&t)&&t.reg==0x993c&&t.quarantine);
        struct ar9287_ht20_power_table p;
        assert(ar9287_ht20_power_table(&r,1,1,0x30,40,&p));
        assert(p.mhz==2412&&p.chain==1&&p.ctl_group==0x30&&!memcmp(p.words,expected,sizeof(expected)));
        struct ar9287_ht20_power_table old=p;
        byte(&r,524,0);assert(!ar9287_ht20_power_table(&r,1,1,0x30,40,&p)&&!memcmp(&old,&p,sizeof(p)));
        byte(&r,524,0x35);byte(&r,476,64);assert(!ar9287_ht20_power_table(&r,1,1,0x30,40,&p));
        byte(&r,476,15);byte(&r,535,32);assert(!ar9287_ht20_power_table(&r,6,1,0x30,40,&p));
        byte(&r,535,0x40|32);
        ini_mock_seed(&m);m.regs[0x8048/4]=0x0200003e;
        assert(!ar9287_ht20_power_stage(&r,1,1,0x30,40,&o,&t)&&!m.writes);
        assert(ar9287_olpc_stage(&r,1,&o,&t));
        for(unsigned i=0;i<6;i++)m.regs[regs[i]/4]=0xc0c0c0c0;
        assert(ar9287_ht20_power_stage(&r,1,1,0x30,40,&o,&t)&&t.writes==6&&t.isolated);
        for(unsigned i=0;i<6;i++)assert(m.regs[regs[i]/4]==(expected[i]|0xc0c0c0c0));
        for(unsigned i=1;i<=6;i++){
            m.lose_at=m.writes+i;
            assert(!ar9287_ht20_power_stage(&r,1,1,0x30,40,&o,&t)&&t.writes==i&&t.quarantine&&t.isolated);
            m.lose_at=0;
        }
        m.regs[0xa390/4]=0;m.ignore_reg=0xa390;
        assert(!ar9287_ht20_power_stage(&r,1,1,0x30,40,&o,&t)&&t.reg==0xa390&&t.quarantine);
    }
    puts("PASS: complete inactive 20MHz CCK/OFDM/HT20 rate table, CTL modes, guard loss and readback");
}
static void station_stage(void){
    struct ar9287_rom r;struct ini_mock m;struct ar9287_ini_trace t;
    struct ar9287_ini_io o={&m,ini_mock_safe,ini_mock_read,ini_mock_write,
        ini_mock_flush,ini_mock_delay,ini_mock_isolate};
    const uint8_t bssid[]={2,0x12,0x34,0x56,0x78,0x9a};
    for(unsigned swap=0;swap<2;swap++){
        seed(&r,swap);memcpy(r.mac,(uint8_t[]){2,1,2,3,4,5},6);
        ini_mock_seed(&m);assert(ar9287_ini_prepare(&r,&o,&t));
        m.regs[0x8004/4]=0x20000000;m.regs[0x800c/4]=0x80000000;m.regs[0x80e4/4]=0x20000000;
        assert(ar9287_station_stage(&r,bssid,0,&o,&t)&&t.writes==7&&t.isolated&&!t.quarantine);
        assert(m.regs[0x8000/4]==0x03020102&&m.regs[0x8004/4]==0x20080504);
        assert(m.regs[0x8008/4]==0x56341202&&m.regs[0x800c/4]==0x80009a78);
        assert(m.regs[0x80e0/4]==UINT32_MAX&&m.regs[0x80e4/4]==0x2000ffff);
        assert(ar9287_station_stage(&r,bssid,2007,&o,&t)&&m.regs[0x800c/4]==0x87d79a78);
        assert(!ar9287_station_stage(&r,bssid,2008,&o,&t)&&!t.writes);
        assert(!ar9287_station_stage(&r,r.mac,1,&o,&t)&&!t.writes);
        for(unsigned i=1;i<=7;i++){
            m.lose_at=m.writes+i;
            assert(!ar9287_station_stage(&r,bssid,0,&o,&t)&&t.writes==i&&t.quarantine);
            m.lose_at=0;
        }
        m.ignore_reg=0x80e0;m.regs[0x80e0/4]=0;
        assert(!ar9287_station_stage(&r,bssid,0,&o,&t)&&t.reg==0x80e0&&t.quarantine);
        m.ignore_reg=0xffff;m.regs[0x803c/4]=0x14;
        assert(!ar9287_station_stage(&r,bssid,0,&o,&t)&&!t.writes&&t.reg==0x803c);
    }
    puts("PASS: isolated station/BSSID, AID, exact mask, reserved bits and guard loss");
}
static void mac_timing(void){
    struct ar9287_rom r;struct ini_mock m;struct ar9287_ini_trace t;
    struct ar9287_ini_io o={&m,ini_mock_safe,ini_mock_read,ini_mock_write,
        ini_mock_flush,ini_mock_delay,ini_mock_isolate};
    for(unsigned swap=0;swap<2;swap++){
        seed(&r,swap);ini_mock_seed(&m);
        assert(ar9287_ini_prepare(&r,&o,&t));
        assert(m.regs[0x801c/4]==0x12e0002b&&m.regs[0x10b0/4]==0x3e38);
        m.regs[0x8014/4]|=0x80008000;
        assert(ar9287_mac_timing_stage(&r,&o,&t)&&t.writes==3&&t.isolated);
        assert(m.regs[0x1030/4]==352&&m.regs[0x1070/4]==880&&m.regs[0x8014/4]==0x88408b00);
        for(unsigned i=1;i<=3;i++){
            m.lose_at=m.writes+i;
            assert(!ar9287_mac_timing_stage(&r,&o,&t)&&t.writes==i&&t.quarantine);
            m.lose_at=0;
        }
        m.regs[0x801c/4]^=1;
        assert(!ar9287_mac_timing_stage(&r,&o,&t)&&!t.writes&&t.reg==0x801c);
        m.regs[0x801c/4]^=1;m.regs[0xa200/4]|=0x80;
        assert(!ar9287_mac_timing_stage(&r,&o,&t)&&!t.writes&&t.reg==0xa200);
        m.regs[0xa200/4]&=~0x80u;m.regs[0x1070/4]=396;m.ignore_reg=0x1070;
        assert(!ar9287_mac_timing_stage(&r,&o,&t)&&t.reg==0x1070&&t.quarantine);
    }
    puts("PASS: guarded 44MHz long-slot MAC timing, exact latency/EIFS, async-FIFO refusal");
}
static void join_stage(void){
    struct ar9287_rom r;struct ini_mock m;struct ar9287_ini_trace t;
    struct ar9287_join_stage_trace j;
    struct ar9287_ini_io o={&m,ini_mock_safe,ini_mock_read,ini_mock_write,
        ini_mock_flush,ini_mock_delay,ini_mock_isolate};
    struct wpa2_join_peer p={.ap={2,0,0,0,0,1},.station={2,1,2,3,4,5},
        .ssid={'A','B','C','D'},.ssid_len=4,.channel=6};
    uint8_t b[AR9287_RX_BYTES];
    unsigned n=frame(b,4,1)-4;b[n++]=1;b[n++]=1;b[n++]=0x8c;n=checksum(b,n);
    for(unsigned swap=0;swap<2;swap++){
        seed(&r,swap);memcpy(r.mac,p.station,6);
        for(unsigned fail=0;fail<=10;fail++){
            ini_mock_seed(&m);assert(ar9287_ini_prepare(&r,&o,&t));
            unsigned prior=m.writes;
            if(fail)m.lose_at=prior+fail;
            int ok=ar9287_join_stage(&r,&p,b,n,&o,&j);
            if(fail){
                assert(!ok&&j.detail.quarantine&&m.writes==prior+fail);
                assert(j.phase==(fail<=3?AR_JOIN_TIMING:AR_JOIN_STATION));
            }else{
                assert(ok&&j.phase==AR_JOIN_STAGED&&j.detail.isolated&&m.writes==prior+10);
                assert(m.regs[0x1030/4]==352&&m.regs[0x1070/4]==880);
                assert(m.regs[0x8000/4]==0x03020102&&m.regs[0x8004/4]==0x80504);
                assert(m.regs[0x8008/4]==2&&m.regs[0x800c/4]==0x100);
                assert(!m.regs[0x803c/4]&&!m.regs[0x981c/4]&&!m.regs[0x0840/4]);
                b[n-1]^=1;assert(!ar9287_join_stage(&r,&p,b,n,&o,&j)&&j.phase==AR_JOIN_PREFLIGHT);
                b[n-1]^=1;r.mac[5]^=1;
                assert(!ar9287_join_stage(&r,&p,b,n,&o,&j)&&m.writes==prior+10);
                r.mac[5]^=1;
            }
        }
    }
    assert(ar9287_join_write_allowed(&p,0x8004,0x80000000,0x80080504));
    assert(!ar9287_join_write_allowed(&p,0x8004,0x80000000,0x80504));
    assert(!ar9287_join_write_allowed(&p,0x8004,0,0x90504));
    assert(ar9287_join_write_allowed(&p,0x800c,0,0x100));
    assert(!ar9287_join_write_allowed(&p,0x800c,0,0x10100));
    assert(ar9287_join_write_allowed(&p,0x80e0,0,0xfffffffe));
    assert(ar9287_join_write_allowed(&p,0x80e0,0xfffffffe,UINT32_MAX));
    assert(!ar9287_join_write_allowed(&p,0x80e0,0,UINT32_MAX));
    assert(!ar9287_join_write_allowed(&p,0x0840,0,1));
    assert(!ar9287_join_write_allowed(&p,0x981c,0,1));
    puts("PASS: selected-peer inactive MAC staging, exact write allowlist and every write guard");
}
static void ini_executor(void){
    struct ar9287_rom r;struct ini_mock m;struct ar9287_ini_trace t;
    struct ar9287_ini_io o={&m,ini_mock_safe,ini_mock_read,ini_mock_write,
        ini_mock_flush,ini_mock_delay,ini_mock_isolate};
    for(unsigned swapped=0;swapped<2;swapped++){
        seed(&r,swapped);ini_mock_seed(&m);
        assert(ar9287_ini_prepare(&r,&o,&t)&&t.phase==AR_INI_DONE&&
            t.isolated&&!t.quarantine&&t.writes==744&&t.overrides==6&&t.skipped==2);
        assert(m.writes==t.writes&&m.analog_delays>40&&m.isolates==1);
        assert(m.regs[0x9964/4]==0x99aabbcc&&m.regs[0x99a4/4]==3&&
            m.regs[0xa39c/4]==3&&m.regs[0x9804/4]==0x3c0&&
            m.regs[0x981c/4]==0&&m.regs[0x8048/4]==0x4200003e);
    }
    ini_mock_seed(&m);m.regs[0x981c/4]=1;
    assert(!ar9287_ini_prepare(&r,&o,&t)&&!m.writes&&t.reg==0x981c&&t.quarantine);
    ini_mock_seed(&m);m.regs[0x4020/4]=0x001811ff;
    assert(!ar9287_ini_prepare(&r,&o,&t)&&!m.writes&&t.reg==0x4020);
    ini_mock_seed(&m);m.ignore_reg=0x8048;
    assert(!ar9287_ini_prepare(&r,&o,&t)&&t.phase==AR_INI_BLOCK&&t.reg==0x8048&&m.writes==1);
    ini_mock_seed(&m);m.ignore_reg=0x9964;
    assert(!ar9287_ini_prepare(&r,&o,&t)&&t.phase==AR_INI_BOARD&&t.reg==0x9964&&t.quarantine);
    ini_mock_seed(&m);m.fail_delay=1;
    assert(!ar9287_ini_prepare(&r,&o,&t)&&t.phase==AR_INI_TABLE&&t.index==0&&t.isolated);
    /* Losing the guard on ANY write must prohibit all further MMIO. */
    for(unsigned i=1;i<=744;i++){
        ini_mock_seed(&m);m.lose_at=i;
        assert(!ar9287_ini_prepare(&r,&o,&t)&&m.writes==i&&t.quarantine&&t.isolated&&m.isolates>=1);
    }
    struct ar9287_board b;
    assert(ar9287_board_decode(&r,&b));
    for(unsigned i=0;i<ar9287_ini_count();i++){
        struct ar9287_reg_setting s;
        assert(ar9287_ini_setting(i,&s));
        if(s.reg==0x4060||s.reg==0x4064)continue;
        assert(ar9287_ini_write_allowed(&b,s.reg)&&s.reg<0xe000&&
               ((0x3f93u>>(s.reg>>12))&1u));
    }
    assert(ar9287_ini_write_allowed(&b,0xd384)&&ar9287_ini_write_allowed(&b,0xb20c));
    assert(!ar9287_ini_write_allowed(&b,0x4060)&&!ar9287_ini_write_allowed(&b,0x4064)&&
        !ar9287_ini_write_allowed(&b,0x404c)&&!ar9287_ini_write_allowed(&b,0x2000)&&
        !ar9287_ini_write_allowed(&b,0x0840)&&!ar9287_ini_write_allowed(&b,0xe000));
    ini_mock_seed(&m);r.valid=0;
    assert(!ar9287_ini_prepare(&r,&o,&t)&&!m.writes);
    puts("PASS: AR9287 inactive INI/board staging, 711 table words, 744 guard-loss fixtures; no live RF");
}
static void board(void){
    struct ar9287_rom r;struct ar9287_board a,b;
    seed(&r,0);assert(ar9287_board_decode(&r,&a)&&a.valid&&a.count==19);
    assert(a.rf_silent==0x1234&&a.pier[0]==112&&a.pier[2]==162&&a.noise[0]==-96);
    assert(a.settings[0].reg==0x9964&&a.settings[0].value==0x99aabbcc);
    assert(a.iq_factory[0]==0x79e&&a.iq_factory[1]==0x43);
    assert(a.settings[15].reg==0x7808&&a.settings[15].delay_us==100);
    assert(a.settings[18].reg==0x78b4&&a.settings[18].value==0x80000000u);
    for(unsigned i=0;i<a.count;i++)assert((a.settings[i].value&~a.settings[i].mask)==0);
    seed(&r,1);assert(ar9287_board_decode(&r,&b)&&!memcmp(&a,&b,sizeof(a)));
    byte(&r,196,111);assert(!ar9287_board_decode(&r,&b)&&!memcmp(&a,&b,sizeof(a)));
    seed(&r,0);r.valid=0;assert(!ar9287_board_decode(&r,&b));
    unsigned n=ar9287_ini_count();struct ar9287_reg_setting s;
    assert(n==711&&ar9287_ini_setting(0,&s)&&s.reg==0x1030&&s.value==0x160);
    assert(ar9287_ini_setting(43,&s)&&s.reg==0x9a00);
    assert(ar9287_ini_setting(301,&s)&&s.reg==0xa300&&s.value==0);
    assert(ar9287_ini_setting(345,&s)&&s.reg==0xa274&&s.value==0x0a1aa000);
    assert(ar9287_ini_setting(346,&s)&&s.reg==0x000c);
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
/* Register model deliberately never calls PCI/MMIO. Exact AR9002
 * register values and ordering are asserted independently of executor. */
enum fault { OK, NO_RF, NO_ARENA, SWAP, TX_ACTIVE, TIMER, STALE,
    DROP_ACK, BAD_POINTER, MASTER_FAIL, GUARD_LOSS, STOP_STUCK,
    DRAIN_STUCK, CORRUPT, ISOLATE_FAIL, TX_DURING, PCU_STUCK, STOP_DELAYED, TAIL_PRESSURE, TAIL_ZERO, TAIL_INVALID, TAIL_STUCK };
struct model {
    uint32_t regs[0x8300/4];
    struct ar9287_rx_desc *d;
    uint8_t *buffer;
    uint32_t *phy_active,*phy_dp,*phy_diag,*phy_cr;
    unsigned *phy_master;
    unsigned fault,master,starts,stops,writes,waits,posted,received,off,invalid,channel,count;
    uint32_t desc_phys,buf_phys;
};
static int mguard(void *p,unsigned ch,int bme){
    struct model *m=p;
    return ch==(m->channel?m->channel:6)&&(!m->phy_active||*m->phy_active==1)&&m->master==(unsigned)bme&&m->fault!=NO_RF&&
        !(m->fault==GUARD_LOSS&&m->received);
}
static int mread(void *p,unsigned r,uint32_t *v){
    struct model *m=p;
    assert(!(r&3)&&r<sizeof(m->regs));*v=m->regs[r/4];return 1;
}
static int mwrite(void *p,unsigned r,uint32_t v){
    struct model *m=p;m->writes++;
    assert(!(r&3)&&r<sizeof(m->regs));
    if(r==0x0008){
        if(v==4){assert(m->master&&m->posted&&m->regs[0x8048/4]==0x0200003e);
            m->starts++;m->regs[r/4]=4;}
        else {assert(v==0x20&&m->master&&m->regs[0x8048/4]==0x0200003e);
            assert(!m->regs[0x803c/4]&&!(m->regs[0x806c/4]&0x01f00000));
            m->stops++;m->regs[r/4]=(m->fault==STOP_STUCK||m->fault==STOP_DELAYED||m->fault==TAIL_STUCK)?0x24:0;}
        if(m->phy_cr)*m->phy_cr=m->regs[r/4];
        return 1;
    }
    assert(r==0x8048||r==0x0034||r==0x810c||r==0x8114||r==0x803c||r==0x000c);
    if(r==0x000c){assert(!m->master&&(v==(m->desc_phys?m->desc_phys:0x200000)||(!v&&m->stops)));
        if(v){m->posted++;if(m->fault==BAD_POINTER)v+=64;}}
    if(r==0x8048&&m->fault==DROP_ACK)v&=~2u;
    if(r==0x8048&&v==0x0200003e&&m->master&&
       (m->fault==PCU_STUCK||m->fault==STOP_DELAYED))m->regs[0x806c/4]=0x00100000;
    if(r==0x803c&&m->master)assert(!v&&m->regs[0x8048/4]==0x0200003e&&
        !(m->regs[0x806c/4]&0x01f00000));
    m->regs[r/4]=v;
    if(r==0x000c&&m->phy_dp)*m->phy_dp=v;
    if(r==0x8048&&m->phy_diag)*m->phy_diag=v;
    return 1;
}
static int mmaster(void *p,int on){
    struct model *m=p;
    if(on){
        assert(!m->master&&m->posted&&m->regs[0x8048/4]==0x0200003e&&
            m->regs[0x000c/4]==(m->desc_phys?m->desc_phys:0x200000)&&m->regs[0x803c/4]==0x14&&
            m->regs[0x0034/4]==5&&m->regs[0x810c/4]==0&&m->regs[0x8114/4]==512);
        m->master=1;if(m->phy_master)*m->phy_master=1;return m->fault!=MASTER_FAIL;
    }
    m->off++;
    if(m->fault==ISOLATE_FAIL)return 0;
    m->master=0;if(m->phy_master)*m->phy_master=0;return 1;
}
static int mdrained(void *p){
    struct model *m=p;return !m->master&&!(m->fault==DRAIN_STUCK&&m->starts);
}
static int marena(void *p,const struct ar9287_rx_burst *b,
    const struct ar9287_rx_desc *d,const uint8_t *const *buf){
    struct model *m=p;
    return !m->master&&m->fault!=NO_ARENA&&b->desc_phys==(m->desc_phys?m->desc_phys:0x200000)&&
        b->count==(m->count?m->count:1)&&b->buf_phys[0]==(m->buf_phys?m->buf_phys:0x210000)&&d==m->d&&buf[0]==m->buffer;
}
static int mwait(void *p){
    struct model *m=p;m->waits++;
    if(m->fault==STOP_DELAYED&&m->master){
        if(m->waits==4)m->regs[0x806c/4]=0;
        if(m->stops&&m->waits==6)m->regs[0x0008/4]=0;
    }
    if(m->master&&m->starts&&!m->received&&m->regs[0x8048/4]==0x1e){
        m->d->status[1]=frame(m->buffer,10,7);
        if(m->channel){m->buffer[50]=m->channel;checksum(m->buffer,m->d->status[1]-4);}
        m->d->status[4]=50u<<24;m->d->status[8]=3;m->received++;
        if(m->fault==CORRUPT)m->d->data+=4096;
        if(m->fault==TX_DURING)m->regs[0x0840/4]=1;
        if(m->fault>=TAIL_PRESSURE){
            uint32_t base=m->desc_phys?m->desc_phys:0x200000;
            m->regs[0x000c/4]=m->fault==TAIL_ZERO?0:
                m->fault==TAIL_INVALID?base+m->count*64:
                base+(m->count-AR9287_RX_TAIL_RESERVE)*64;
        }
    }
    return 1;
}
static void executor(void){
    for(unsigned f=OK;f<=STOP_DELAYED;f++){
        struct model m={.fault=f,.channel=(f>=PCU_STUCK||f==STOP_STUCK)?11:6};struct ar9287_rx_burst b;
        struct ar9287_rx_desc d;uint8_t data[AR9287_RX_BYTES];
        const uint8_t *buf[]={data};uint64_t phys[]={0x210000};
        m.d=&d;m.buffer=data;
        assert(ar9287_rx_prepare(&b,&d,0x200000,phys,1));
        if(f==SWAP)m.regs[0x0014/4]=4;
        if(f==TX_ACTIVE)m.regs[0xa00/4]=1;
        if(f==TIMER)m.regs[0x8240/4]=4;
        if(f==STALE)d.status[8]=1;
        struct ar9287_rx_io io={&m,mguard,mread,mwrite,mmaster,mdrained,marena,mwait};
        struct ar9287_scan_result r={.count=2};struct ar9287_scan_result old=r;
        struct ar9287_rx_trace t;
        int ok=ar9287_rx_run(&io,&b,&d,buf,m.channel,3,&r,&t);
        if(f==OK||f==STOP_DELAYED){
            assert(ok&&t.phase==AR_RX_DONE&&t.stopped&&t.isolated&&!t.quarantine);
            assert(r.count==1&&r.accepted==1&&r.aps[0].ssid_len==10&&r.aps[0].rssi==50);
            assert(!m.master&&m.starts==1&&m.stops==1&&m.off==1&&m.waits==(f==STOP_DELAYED?6u:3u));
            assert(!m.regs[0x000c/4]&&!m.regs[0x803c/4]);
        }else{
            assert(!ok&&t.quarantine&&!memcmp(&r,&old,sizeof(r)));
            if(f<=STALE)assert(!m.writes&&!m.master&&!m.off);
            else if(f==ISOLATE_FAIL)assert(m.master&&!t.isolated&&t.stopped);
            else assert(!m.master&&t.isolated&&m.off);
            if(f==DROP_ACK||f==BAD_POINTER)assert(!m.starts&&t.phase==AR_RX_STAGE);
            if(f==GUARD_LOSS||f==TX_DURING)assert(t.phase==AR_RX_DWELL&&!m.stops);
            if(f==STOP_STUCK)assert(t.phase==AR_RX_STOP&&!t.stopped&&m.waits==103&&
                t.reg==0x0008&&t.observed==0x24);
            if(f==PCU_STUCK)assert(t.phase==AR_RX_STOP&&!t.stopped&&!m.stops&&
                t.reg==0x806c&&t.observed==0x00100000);
            if(f==DRAIN_STUCK)assert(t.phase==AR_RX_ISOLATE&&t.stopped&&m.waits==103);
            if(f==CORRUPT)assert(t.phase==AR_RX_COLLECT&&t.stopped);
        }
    }
    puts("PASS: AR9287 RX control register model; 18 success/refusal fixtures, no live RF");
}
static void tail_pressure(void){
    static struct ar9287_rx_desc d[AR9287_RX_MAX];
    static uint8_t data[AR9287_RX_MAX][AR9287_RX_BYTES];
    const uint8_t *buf[AR9287_RX_MAX];uint64_t phys[AR9287_RX_MAX];
    for(unsigned i=0;i<AR9287_RX_MAX;i++){buf[i]=data[i];phys[i]=0x210000+4096u*i;}
    for(unsigned f=TAIL_PRESSURE;f<=TAIL_STUCK;f++){
        struct model m={.fault=f,.channel=11,.count=AR9287_RX_MAX,.d=d,.buffer=data[0]};
        struct ar9287_rx_burst b;
        assert(ar9287_rx_prepare(&b,d,0x200000,phys,AR9287_RX_MAX));
        assert(d[AR9287_RX_MAX-1].link==0);
        struct ar9287_rx_io io={&m,mguard,mread,mwrite,mmaster,mdrained,marena,mwait};
        struct ar9287_scan_result r={.count=2},old=r;
        struct ar9287_rx_trace t;
        int ok=ar9287_rx_run(&io,&b,d,buf,11,15,&r,&t);
        assert(!m.master&&t.isolated&&t.rx_dp_valid);
        if(f==TAIL_PRESSURE||f==TAIL_ZERO){
            assert(ok&&t.early_stop&&t.stopped&&!t.quarantine&&m.waits==1);
            assert(r.saturated==1&&r.count==1&&r.accepted==1);
        }else{
            assert(!ok&&t.quarantine&&!memcmp(&r,&old,sizeof(r)));
            if(f==TAIL_INVALID)assert(!t.early_stop&&t.reg==0xc&&!m.stops);
            else assert(t.early_stop&&!t.stopped&&t.reg==8&&t.observed==0x24&&m.waits==101);
        }
    }
    puts("PASS: AR9287 channel 11 finite-chain headroom, zero/invalid RXDP, exact persistent RXE/RXD refusal");
}
static void channels(void){
    struct ar9287_rom r;struct ar9287_channel c;
    seed(&r,0);
    assert(ar9287_channel_plan(&r,1,&c)&&c.mhz==2412&&c.synth==0x30a0cccc&&
           c.timing3==0xa9d26000&&c.halfgi==0x4c6b3);
    assert(ar9287_channel_plan(&r,6,&c)&&c.mhz==2437&&c.synth==0x30a27777&&
           c.timing3==0xa8146000&&c.halfgi==0x4ba23);
    assert(ar9287_channel_plan(&r,11,&c)&&c.mhz==2462&&c.synth==0x30a42222&&
           c.timing3==0xa65e6000&&c.halfgi==0x4ade3);
    struct ar9287_channel saved=c;
    assert(!ar9287_channel_plan(&r,12,&c)&&!memcmp(&saved,&c,sizeof(c)));
    assert(!ar9287_channel_plan(&r,14,&c)&&!ar9287_channel_plan(&r,0,&c));
    byte(&r,197,172);
    assert(ar9287_channel_plan(&r,13,&c)&&c.mhz==2472&&c.synth==0x30a4cccc&&
           c.timing3==0xa5b26000&&c.halfgi==0x4a903);
    for(unsigned ch=1;ch<=13;ch++)assert(ar9287_channel_plan(&r,ch,&c)&&c.mhz==2412+5*(ch-1));
    seed(&r,1);assert(ar9287_channel_plan(&r,6,&c)&&c.synth==0x30a27777);
    r.revision=3;assert(!ar9287_channel_plan(&r,6,&c));r.revision=2;
    r.valid=0;assert(!ar9287_channel_plan(&r,6,&c));
    puts("PASS: AR9287 revision 2 channel centres, fractional synth, normal/short-GI coefficients");
}
enum phy_fault { PHY_OK, PHY_RF_OFF, PHY_WRONG_SREV, PHY_UNPREPARED, PHY_BME,
    PHY_TX_ACTIVE, PHY_BAD_MODE, PHY_WRONG_CHAIN, PHY_STALE, PHY_REQ_FAIL,
    PHY_GRANT_TIMEOUT, PHY_SYNTH_FAIL, PHY_RELEASE_TIMEOUT, PHY_AGC_TIMEOUT,
    PHY_NF_TIMEOUT, PHY_NF_BAD, PHY_IQ_TIMEOUT, PHY_IQ_BAD, PHY_LOST, PHY_ISOLATE_FAIL, PHY_AGC_IGNORED, PHY_NF_IGNORED, PHY_NF_MODE_IGNORED, PHY_NF_MODE_STUCK, PHY_IQ_IGNORED, PHY_ACT_IGNORED, PHY_STOP_IGNORED, PHY_SPUR_IGNORED, PHY_FACTORY_IGNORED };
struct phy_model {
    uint32_t reg[0xb000/4],srev;
    unsigned fault,master,writes,delays,isolations,agc,nf,nf_load,iq,factory_writes,settled,loss,cold,active_count,stop_count,lose_at,channel;
};
static unsigned model_channel(const struct phy_model *m){return m->channel?m->channel:6;}
static uint32_t model_synth(const struct phy_model *m){return 0xf0000000u|(((2412u+5*(model_channel(m)-1))<<16)/15);}
static int p_safe(void *ctx,unsigned ch){
    struct phy_model *m=ctx;
    return ch==model_channel(m)&&m->srev==0x001812ff&&!m->master&&!m->loss&&m->fault!=PHY_RF_OFF&&(!m->lose_at||m->writes<m->lose_at)&&
        (!m->cold||(!m->reg[0x000c/4]&&!(m->reg[0x0008/4]&4u)));
}
static int p_prepared(void *ctx,const struct ar9287_channel *c){
    struct phy_model *m=ctx;
    return m->fault!=PHY_UNPREPARED&&c->channel==model_channel(m)&&c->rx_mask==3&&c->synth==(model_synth(m)&0x3fffffffu);
}
static int p_read(void *ctx,unsigned reg,uint32_t *v){
    struct phy_model *m=ctx;assert(!(reg&3)&&reg<sizeof(m->reg));
    *v=m->reg[reg/4];return 1;
}
static int p_write(void *ctx,unsigned reg,uint32_t v){
    struct phy_model *m=ctx;assert(p_safe(ctx,model_channel(m)));m->writes++;
    assert(!(reg&3)&&reg<sizeof(m->reg));
    /* Explicit register allowlist: no legacy ADC_CTL, MAC/TX or PCI DMA. */
    assert(reg==0x997c||reg==0xa1f4||reg==0xa1f8||reg==0xa1fc||reg==0x9874||
           reg==0x9814||reg==0x99d0||reg==0x9860||reg==0x9920||reg==0xa920||reg==0x99f0||
           (m->cold&&(reg==0x981c||reg==0xa22c||reg==0x994c||reg==0x99a0||reg==0x99c0||
           (reg>=0x9980&&reg<=0x999c)||(reg>=0x9900&&reg<=0x990c)||
           reg==0x99d4||reg==0x99d8||(reg>=0xa3a0&&reg<=0xa3c4))));
    if(reg==0x981c){
        assert(m->cold&&v<=1);
        if(v){assert(m->reg[0x9874/4]==model_synth(m)&&!m->reg[0x997c/4]);m->active_count++;
            if(m->fault==PHY_ACT_IGNORED)return 1;
        }else {m->stop_count++;if(m->fault==PHY_STOP_IGNORED)return 1;}
    }
    if(reg==0x994c&&m->fault==PHY_SPUR_IGNORED)return 1;
    if(reg==0x997c){
        assert(v<=1);
        if(v&&m->fault==PHY_REQ_FAIL)return 1;
        if(!v&&m->fault!=PHY_RELEASE_TIMEOUT)m->reg[0x9c20/4]=0;
    }
    if(reg==0xa1f4||reg==0xa1f8||reg==0xa1fc||reg==0x9874)
        assert(m->cold?!m->reg[0x981c/4]&&!m->reg[0x997c/4]:m->reg[0x997c/4]==1&&m->reg[0x9c20/4]==1);
    if(reg==0x9874){
        assert(v==model_synth(m)&&m->reg[0xa1f4/4]==0x00fffeff&&
               m->reg[0xa1f8/4]==0x00f5f9ff&&m->reg[0xa1fc/4]==0xb79f6427);
        if(m->fault==PHY_SYNTH_FAIL)v^=1;
    }
    if(reg==0x9814||reg==0x99d0)assert((m->cold?!m->reg[0x981c/4]:m->settled)&&!m->reg[0x997c/4]&&!m->reg[0x9c20/4]);
    if(reg==0x9860&&(v&1)){assert((v&0x10000)&&m->reg[0x981c/4]&&m->settled);m->agc++;if(m->fault==PHY_AGC_IGNORED)v&=~1u;}
    if(reg==0x9860){
        if(m->fault==PHY_NF_MODE_IGNORED)v&=~0x8000u;
        if(m->fault==PHY_NF_MODE_STUCK&&m->nf)v|=0x8000u;
        if(v&2){
            assert(m->agc&&!(v&0x10000));
            /* Load without enable clears immediately, reproducing the
             * physical Acer observation; does not generate a CCA result. */
            if(!(v&0x8000)){m->nf_load++;v&=~2u;}
            else{
                assert(!(v&0x20000));m->nf++;
                if(m->fault==PHY_NF_IGNORED)v&=~2u;
            }
        }
    }
    if(reg==0x9920&&(v&0x10000)){assert(m->nf&&m->reg[0x99f0/4]==0&&(v&0xf000)==0xa000);m->iq++;if(m->fault==PHY_IQ_IGNORED)v&=~0x10000u;}
    if((reg==0x9920||reg==0xa920)&&!(v&0x10000)&&!(v&0x800)&&m->nf){
        if(m->fault==PHY_FACTORY_IGNORED&&reg==0xa920)return 1;
        m->factory_writes++;
    }
    if(reg==0x9920&&(v&0x800))assert((m->iq||m->factory_writes>=2)&&!(v&0x10000));
    m->reg[reg/4]=v;return 1;
}
static int p_delay(void *ctx,unsigned us){
    struct phy_model *m=ctx;m->delays++;
    assert(us==10||us==200);
    if(m->reg[0x997c/4]&&m->fault!=PHY_GRANT_TIMEOUT)m->reg[0x9c20/4]=1;
    if(us==200){assert(m->reg[0x9874/4]==model_synth(m));m->settled=1;}
    if(m->fault==PHY_LOST&&m->settled)m->loss=1;
    if(m->fault!=PHY_AGC_TIMEOUT)m->reg[0x9860/4]&=~1u;
    if(m->fault!=PHY_NF_TIMEOUT&&(m->reg[0x9860/4]&2u)){
        assert(m->reg[0x9860/4]&0x8000u);
        m->reg[0x9864/4]=m->fault==PHY_NF_BAD?0:402u<<20;
        m->reg[0xa864/4]=397u<<20;
        m->reg[0x9860/4]&=~2u;
    }
    if(m->fault!=PHY_IQ_TIMEOUT)m->reg[0x9920/4]&=~0x10000u;
    return 1;
}
static int p_isolate(void *ctx){
    struct phy_model *m=ctx;m->isolations++;
    return !m->master&&m->fault!=PHY_ISOLATE_FAIL;
}
static void phy_executor(void){
    for(unsigned fault=PHY_OK;fault<=PHY_IQ_IGNORED;fault++){
        struct phy_model m={.srev=0x001812ff,.fault=fault};
        struct ar9287_rom r;seed(&r,0);
        m.reg[0x981c/4]=1;m.reg[0xa200/4]=4;m.reg[0x9804/4]=0xbc0;
        m.reg[0x99a4/4]=m.reg[0xa39c/4]=3;
        m.reg[0x8048/4]=0x0200003e;m.reg[0x9874/4]=0xc0000000;
        m.reg[0x9914/4]=1000;m.reg[0x9814/4]=0x1234;m.reg[0x99d0/4]=0x80000000;
        m.reg[0x9860/4]=0x100000;m.reg[0x9864/4]=402u<<20;m.reg[0xa864/4]=397u<<20;
        m.reg[0x9c10/4]=m.reg[0x9c14/4]=65536;m.reg[0x9c18/4]=5120;
        m.reg[0xac10/4]=65536;m.reg[0xac14/4]=32768;m.reg[0xac18/4]=0u-1920;
        if(fault==PHY_WRONG_SREV)m.srev=UINT32_MAX;
        if(fault==PHY_BME)m.master=1;
        if(fault==PHY_TX_ACTIVE)m.reg[0xa00/4]=1;
        if(fault==PHY_BAD_MODE)m.reg[0x9804/4]|=4;
        if(fault==PHY_WRONG_CHAIN)m.reg[0xa39c/4]=1;
        if(fault==PHY_STALE)m.reg[0x9860/4]|=1;
        if(fault==PHY_NF_BAD)m.reg[0x9864/4]=0;
        if(fault==PHY_IQ_BAD)m.reg[0x9c14/4]=0;
        struct ar9287_phy_io io={&m,p_safe,p_prepared,p_read,p_write,p_delay,p_isolate};
        struct ar9287_phy_result result={.noise={17,18}},before=result;
        struct ar9287_phy_trace t;
        int ok=ar9287_phy_run(&r,6,&io,&result,&t);
        if(fault==PHY_OK){
            assert(ok&&t.phase==AR_PHY_DONE&&t.rf_released&&t.isolated&&!t.quarantine);
            assert(result.agc_done&&result.nf_done&&result.iq_done&&result.noise[0]==-110&&result.noise[1]==-115);
            assert(result.iq[0]==0x6c0&&result.iq[1]==0xaf&&m.reg[0x9920/4]==0xaec0&&m.reg[0xa920/4]==0xaf);
            assert(m.reg[0x9814/4]==0xa8147234&&m.reg[0x99d0/4]==0x8004ba23);
            assert(m.agc==1&&m.nf==1&&!m.nf_load&&!(m.reg[0x9860/4]&0x38003u)&&m.iq==1&&m.isolations==1&&!m.master);
        }else{
            assert(!ok&&t.quarantine&&!memcmp(&result,&before,sizeof(result)));
            if(fault<=PHY_STALE)assert(!m.writes&&!m.isolations&&t.phase==AR_PHY_PREFLIGHT);
            else assert(m.isolations);
            if(fault==PHY_REQ_FAIL||fault==PHY_GRANT_TIMEOUT)assert(t.phase==AR_PHY_RF_BUS&&t.rf_released);
            if(fault==PHY_SYNTH_FAIL)assert(t.phase==AR_PHY_TUNE&&t.reg==0x9874&&t.rf_released);
            if(fault==PHY_RELEASE_TIMEOUT)assert(t.phase==AR_PHY_RELEASE&&!t.rf_released);
            if(fault==PHY_AGC_TIMEOUT||fault==PHY_AGC_IGNORED)assert(t.phase==AR_PHY_AGC&&t.reg==0x9860);
            if(fault==PHY_NF_TIMEOUT||fault==PHY_NF_BAD||fault==PHY_NF_IGNORED||fault==PHY_NF_MODE_IGNORED||fault==PHY_NF_MODE_STUCK)assert(t.phase==AR_PHY_NF);
            if(fault==PHY_IQ_TIMEOUT||fault==PHY_IQ_BAD||fault==PHY_IQ_IGNORED)assert(t.phase==AR_PHY_IQ);
            if(fault==PHY_LOST)assert(t.phase==AR_PHY_TUNE&&!t.rf_released&&m.loss&&m.reg[0x997c/4]==1);
            if(fault==PHY_ISOLATE_FAIL)assert(!t.isolated&&t.rf_released);
        }
    }
    puts("PASS: AR9287 PHY register model, 25 calibration success/refusal fixtures; no RF, TX or DMA");
}
static void cold_seed(struct phy_model *m,struct ar9287_rom *r,unsigned fault){
    memset(m,0,sizeof(*m));seed(r,0);m->srev=0x001812ff;m->cold=1;m->fault=fault;
    word(r,175,1400,2);word(r,179,0x8000,2);
    m->reg[0xa200/4]=4;m->reg[0x9804/4]=0xbc0;m->reg[0x99a4/4]=m->reg[0xa39c/4]=3;
    m->reg[0x8048/4]=0x0200003e;m->reg[0x9874/4]=0xc0000000;m->reg[0x9914/4]=1000;
    m->reg[0x9860/4]=0x100000;m->reg[0x9864/4]=402u<<20;m->reg[0xa864/4]=397u<<20;
    m->reg[0x9c10/4]=m->reg[0x9c14/4]=65536;m->reg[0x9c18/4]=5120;
    m->reg[0xac10/4]=65536;m->reg[0xac14/4]=32768;m->reg[0xac18/4]=0u-1920;
}
struct first_action_fixture {struct phy_model *m;unsigned calls,refuse;};
static int first_action(void *arg,const struct ar9287_phy_result *c){
    struct first_action_fixture *f=arg;f->calls++;
    assert(c->agc_done&&c->nf_done&&c->iq_factory&&!c->iq_done);
    assert(f->m->reg[0x981c/4]==1&&!f->m->master&&!f->m->reg[0x832c/4]);
    if(f->refuse)return f->refuse==2;
    /* Model the physical executor's mandatory PHY deactivation. */
    return p_write(f->m,0x981c,0);
}
static void first_phy(void){
    struct phy_model m;struct ar9287_rom r;struct ar9287_phy_result cal;
    struct ar9287_phy_trace t;struct ar9287_phy_io io={&m,p_safe,p_prepared,p_read,p_write,p_delay,p_isolate};
    struct first_action_fixture a={.m=&m};
    cold_seed(&m,&r,PHY_OK);
    assert(ar9287_phy_first_tx(&r,6,&io,first_action,&a,&cal,&t)&&a.calls==1&&
        t.phy_inactive&&t.isolated&&!t.quarantine&&!m.reg[0x981c/4]&&m.stop_count==1);
    cold_seed(&m,&r,PHY_OK);a.calls=0;a.refuse=1;
    assert(!ar9287_phy_first_tx(&r,6,&io,first_action,&a,&cal,&t)&&a.calls==1&&
        t.phase==AR_PHY_TRANSMIT&&t.quarantine&&t.isolated&&!m.reg[0x981c/4]);
    cold_seed(&m,&r,PHY_OK);a.calls=0;a.refuse=2;
    assert(!ar9287_phy_first_tx(&r,6,&io,first_action,&a,&cal,&t)&&a.calls==1&&
        t.quarantine&&t.isolated&&!m.reg[0x981c/4]);
    cold_seed(&m,&r,PHY_NF_TIMEOUT);a.calls=0;a.refuse=0;
    assert(!ar9287_phy_first_tx(&r,6,&io,first_action,&a,&cal,&t)&&!a.calls&&t.quarantine);
    puts("PASS: first-frame active PHY handoff, calibration refusal and RF teardown");
}
static void cold_phy_executor(void){
    struct phy_model m;struct ar9287_rom r;struct ar9287_spur_plan s;
    cold_seed(&m,&r,PHY_OK);
    assert(ar9287_spur_plan(&r,6,&s)&&s.enabled&&s.offset_mhz==3&&s.pilot[2]==0x300&&s.viterbi[4]==0x50000);
    word(&r,175,1340,2);
    assert(ar9287_spur_plan(&r,6,&s)&&s.enabled&&s.offset_mhz==-3&&s.pilot[1]==0x300000&&s.viterbi[3]==0x1400);
    word(&r,175,1270,2);assert(ar9287_spur_plan(&r,6,&s)&&!s.enabled&&!s.timing11);
    word(&r,175,0x8000,2);assert(ar9287_spur_plan(&r,6,&s)&&!s.enabled);
    word(&r,175,0xffff,2);assert(!ar9287_spur_plan(&r,6,&s));
    seed(&r,1);word(&r,175,1400,2);assert(ar9287_spur_plan(&r,6,&s)&&s.offset_mhz==3);
    struct ar9287_phy_io io={&m,p_safe,p_prepared,p_read,p_write,p_delay,p_isolate};
    struct ar9287_phy_result result;struct ar9287_phy_trace t;
    cold_seed(&m,&r,PHY_OK);
    assert(ar9287_phy_cold_probe(&r,6,&io,&result,&t)&&t.phase==AR_PHY_DONE&&
        t.phy_inactive&&t.isolated&&!t.quarantine&&m.active_count==1&&m.stop_count==1&&
        !m.reg[0x981c/4]&&m.agc==1&&m.nf==1&&!m.nf_load&&!(m.reg[0x9860/4]&0x38003u)&&m.iq==1&&m.reg[0xa3b0/4]==0x300);
    unsigned writes=m.writes;
    cold_seed(&m,&r,PHY_OK);
    word(&r,175,0x8000,2);m.reg[0xa3b0/4]=0x1234;m.reg[0x99a0/4]=0x4000;
    assert(ar9287_phy_cold_probe(&r,6,&io,&result,&t)&&!m.reg[0xa3b0/4]&&!m.reg[0x99a0/4]);
    const unsigned faults[]={PHY_RF_OFF,PHY_UNPREPARED,PHY_SPUR_IGNORED,PHY_SYNTH_FAIL,
        PHY_ACT_IGNORED,PHY_AGC_TIMEOUT,PHY_NF_TIMEOUT,PHY_IQ_TIMEOUT,PHY_STOP_IGNORED,PHY_LOST,PHY_ISOLATE_FAIL};
    for(unsigned i=0;i<sizeof(faults)/sizeof(faults[0]);i++){
        cold_seed(&m,&r,faults[i]);struct ar9287_phy_result previous=result;
        assert(!ar9287_phy_cold_probe(&r,6,&io,&result,&t)&&t.quarantine&&
            !memcmp(&result,&previous,sizeof(result)));
        if(faults[i]==PHY_SPUR_IGNORED)assert(t.phase==AR_PHY_SPUR&&!m.active_count);
        if(faults[i]==PHY_ACT_IGNORED)assert(t.phase==AR_PHY_ACTIVATE&&t.phy_inactive);
        if(faults[i]==PHY_STOP_IGNORED)assert(t.phase==AR_PHY_DEACTIVATE&&!t.phy_inactive);
        if(faults[i]==PHY_AGC_TIMEOUT||faults[i]==PHY_NF_TIMEOUT||faults[i]==PHY_IQ_TIMEOUT)
            assert(t.phy_inactive&&!m.reg[0x981c/4]);
    }
    /* Refuse active self-generated TX, RX DP or interrupt mask before tuning. */
    const unsigned unsafe[]={0x832c,0x000c,0x4030,0x403c};
    for(unsigned i=0;i<sizeof(unsafe)/sizeof(unsafe[0]);i++){
        cold_seed(&m,&r,PHY_OK);m.reg[unsafe[i]/4]=1;
        assert(!ar9287_phy_cold_probe(&r,6,&io,&result,&t)&&!m.writes&&t.quarantine);
    }
    for(unsigned i=1;i<=writes;i++){
        cold_seed(&m,&r,PHY_OK);m.lose_at=i;
        assert(!ar9287_phy_cold_probe(&r,6,&io,&result,&t)&&t.quarantine&&m.writes==i&&t.isolated);
    }
    puts("PASS: AR9287 cold start, spur masks, AGC/NF/IQ, verified deactivation and per-write guard-loss fixtures");
}
static void acer_nf_fixture(void){
    struct phy_model m;struct ar9287_rom rom;cold_seed(&m,&rom,PHY_OK);
    m.channel=1;
    m.reg[0x9860/4]=0x000c0d20u;
    m.reg[0x9864/4]=m.reg[0xa864/4]=0; /* no trusted prior measurement */
    /* Reproduce the prior load command's immediate readback, then
     * reset the fixture and prove the actual new measurement path. */
    m.agc=1;
    assert(p_write(&m,0x9860,0x000c0d22u)&&m.reg[0x9860/4]==0x000c0d20u&&
        m.nf_load==1&&!m.nf&&!m.reg[0x9864/4]);
    cold_seed(&m,&rom,PHY_OK);m.channel=1;
    m.reg[0x9860/4]=0x000c0d20u;
    m.reg[0x9864/4]=m.reg[0xa864/4]=0;
    struct ar9287_phy_io io={&m,p_safe,p_prepared,p_read,p_write,p_delay,p_isolate};
    struct ar9287_phy_result cal;struct ar9287_phy_trace trace;
    assert(ar9287_phy_cold_probe(&rom,1,&io,&cal,&trace));
    assert(cal.nf_done&&cal.noise[0]==-110&&cal.noise[1]==-115);
    assert(m.nf==1&&!m.nf_load&&m.reg[0x9860/4]==0x000c0d20u&&trace.phy_inactive&&trace.isolated);
    cold_seed(&m,&rom,PHY_NF_IGNORED);m.channel=1;
    m.reg[0x9860/4]=0x000c0d20u;
    assert(!ar9287_phy_cold_probe(&rom,1,&io,&cal,&trace)&&trace.phase==AR_PHY_NF&&
        trace.reg==0x9860&&trace.observed==0x000c8d20u&&trace.quarantine&&trace.phy_inactive);
    puts("PASS: Acer channel 1 AGC 000c0d20: real NF mode, ignored trigger refused, no stale CCA");
}
static void cold_rx_session(void){
    const unsigned rxfaults[]={OK,NO_ARENA,MASTER_FAIL,CORRUPT,GUARD_LOSS,STOP_STUCK,ISOLATE_FAIL,OK,OK};
    for(unsigned i=0;i<sizeof(rxfaults)/sizeof(rxfaults[0]);i++){
        struct phy_model p;struct ar9287_rom rom;
        cold_seed(&p,&rom,i==7?PHY_STOP_IGNORED:i==8?PHY_FACTORY_IGNORED:PHY_IQ_TIMEOUT);
        p.reg[0x9920/4]=0x0490a000; /* before DO_CAL; old trigger -> 0491a000 */
        if(i==0){
            struct ar9287_phy_io probe={&p,p_safe,p_prepared,p_read,p_write,p_delay,p_isolate};
            struct ar9287_phy_result before;struct ar9287_phy_trace trace;p.channel=1;
            assert(!ar9287_phy_cold_probe(&rom,1,&probe,&before,&trace));
            assert(trace.phase==AR_PHY_IQ&&trace.reg==0x9920&&trace.observed==0x0491a000&&trace.phy_inactive);
            cold_seed(&p,&rom,PHY_IQ_TIMEOUT);p.reg[0x9920/4]=0x0490a000;
        }
        struct ar9287_rx_desc d;struct ar9287_rx_burst b;
        uint8_t data[AR9287_RX_BYTES];const uint8_t *buf[]={data};uint64_t phys[]={0x210000};
        assert(ar9287_rx_prepare(&b,&d,0x200000,phys,1));
        struct model m={.fault=rxfaults[i],.d=&d,.buffer=data,.phy_active=&p.reg[0x981c/4],
            .phy_dp=&p.reg[0x000c/4],.phy_diag=&p.reg[0x8048/4],.phy_cr=&p.reg[0x0008/4],.phy_master=&p.master};
        m.regs[0x8048/4]=0x0200003e;
        struct ar9287_phy_io pi={&p,p_safe,p_prepared,p_read,p_write,p_delay,p_isolate};
        struct ar9287_rx_io ri={&m,mguard,mread,mwrite,mmaster,mdrained,marena,mwait};
        struct ar9287_phy_result cal={.noise={17,18}},oldcal=cal;
        struct ar9287_scan_result out={.count=2},oldout=out;
        struct ar9287_phy_trace pt;struct ar9287_rx_trace rt;
        int ok=ar9287_phy_rx_session(&rom,6,&pi,&ri,&b,&d,buf,3,&cal,&pt,&out,&rt);
        if(!i){
            assert(ok&&cal.iq_factory&&!cal.iq_done&&!p.iq&&cal.iq[0]==0x79e&&cal.iq[1]==0x43);
            assert(ok&&pt.rx_verified&&pt.phy_inactive&&pt.isolated&&rt.stopped&&rt.isolated&&
                !pt.quarantine&&!rt.quarantine&&out.count==1&&!p.reg[0x981c/4]&&!p.master);
            struct ar9287_scan_series series;
            assert(ar9287_series_begin(&rom,1u<<5,&series)&&ar9287_series_record(&series,6,&cal,&pt,&out,&rt));
        }else{
            assert(!ok&&pt.quarantine&&rt.quarantine&&!memcmp(&out,&oldout,sizeof(out))&&
                !memcmp(&cal,&oldcal,sizeof(cal)));
            if(i==7)assert(rt.stopped&&rt.isolated&&pt.phase==AR_PHY_DEACTIVATE&&!pt.phy_inactive);
            if(i==8)assert(pt.phase==AR_PHY_IQ&&pt.reg==0xa920&&!p.iq&&!m.master);
        }
    }
    puts("PASS: Acer IQ 0491a000 busy reproduced; factory-only passive IQ, RX + shutdown, no publication on DMA/PHY failure");
}
static void series(void){
    struct ar9287_rom rom;seed(&rom,0);byte(&rom,197,172);
    rom.radio.state=AR_RADIO_ON;
    struct ar9287_survey survey;assert(ar9287_survey_plan(&rom,&survey)&&survey.count==13);
    struct ar9287_scan_series s;
    struct ar9287_scan_result out={.accepted=123},r={.count=1,.accepted=2,.dropped=1};
    struct ar9287_phy_result phy={.agc_done=1,.nf_done=1,.iq_factory=1};
    struct ar9287_board board;assert(ar9287_board_decode(&rom,&board));
    memcpy(phy.iq,board.iq_factory,sizeof(phy.iq));
    struct ar9287_phy_trace pt={.phase=AR_PHY_DONE,.isolated=1,.rf_released=1,.phy_inactive=1,.rx_verified=1};
    struct ar9287_rx_trace rt={.phase=AR_RX_DONE,.isolated=1,.stopped=1};
    r.aps[0]=(struct ar9287_ap){.bssid={2,1,2,3,4,5},.ssid={'A'},.ssid_len=1,.channel=1,.rssi=34,.security=AR9287_PRIVACY|AR9287_RSN};
    assert(!ar9287_series_begin(&rom,0,&s)&&s.failed);
    assert(!ar9287_series_begin(&rom,1u<<13,&s)&&s.failed);
    seed(&rom,0);assert(!ar9287_series_begin(&rom,1u<<12,&s)&&s.failed);
    byte(&rom,197,172);
    assert(ar9287_series_begin(&rom,0x1fff,&s));
    for(unsigned ch=1;ch<=13;ch++){
        assert(!ar9287_series_publish(&s,&out)&&out.accepted==123);
        assert(ar9287_channel_plan(&rom,ch,&phy.channel));
        r.aps[0].channel=ch;
        assert(ar9287_series_record(&s,ch,&phy,&pt,&r,&rt));
    }
    assert(ar9287_series_publish(&s,&out)&&out.count==13&&out.accepted==26&&out.dropped==13);
    assert(out.aps[12].channel==13);
    /* An incomplete, refused, or duplicate run must not leave cached results. */
    assert(!ar9287_series_record(&s,13,&phy,&pt,&r,&rt)&&s.failed&&!s.cache.count);
    assert(!ar9287_series_publish(&s,&out)&&out.count==13);
    for(unsigned fault=0;fault<11;fault++){
        assert(ar9287_series_begin(&rom,1,&s));
        assert(ar9287_channel_plan(&rom,1,&phy.channel));r.aps[0].channel=1;
        struct ar9287_phy_result p=phy;struct ar9287_phy_trace t=pt;
        struct ar9287_rx_trace x=rt;struct ar9287_scan_result v=r;
        unsigned ch=1;
        if(fault==0)p.iq_factory=0;
        if(fault==1)t.quarantine=1;
        if(fault==2)x.isolated=0;
        if(fault==3)x.stopped=0;
        if(fault==4)v.aps[0].channel=2;
        if(fault==5)v.aps[0].ssid_len=33;
        if(fault==6)v.accepted=AR9287_RX_MAX+1;
        if(fault==7)ch=2;
        if(fault==8)t.rx_verified=0;
        if(fault==9)p.iq[0]^=1;
        if(fault==10)p.iq_done=1;
        assert(!ar9287_series_record(&s,ch,&p,&t,&v,&x)&&s.failed&&!s.cache.count);
        assert(!ar9287_series_publish(&s,&out));
    }
    /* Empty results are legitimate only after every selected channel finishes. */
    assert(ar9287_series_begin(&rom,1,&s));r=(struct ar9287_scan_result){0};
    assert(ar9287_series_record(&s,1,&phy,&pt,&r,&rt));
    assert(ar9287_series_publish(&s,&out)&&!out.count);
    ar9287_series_abort(&s);assert(!ar9287_series_publish(&s,&out));
    puts("PASS: Acer 13-channel survey publication, explicit mask, no partial/stale results and PHY/RX refusal fixtures");
}
/* Exercise the real session executor across all channels without
 * reseeding the PHY register file; fresh DMA addresses each time. */
static void consecutive_sessions(void){
    struct phy_model p;struct ar9287_rom rom;cold_seed(&p,&rom,PHY_OK);
    byte(&rom,197,172);
    struct ar9287_scan_series series;
    assert(ar9287_series_begin(&rom,0x1fff,&series));
    for(unsigned ch=1;ch<=13;ch++){
        p.channel=ch;p.settled=0;
        struct ar9287_rx_desc d;struct ar9287_rx_burst b;
        uint8_t data[AR9287_RX_BYTES];const uint8_t *buf[]={data};
        uint32_t base=0x200000+ch*0x20000;uint64_t phys[]={base+4096};
        assert(ar9287_rx_prepare(&b,&d,base,phys,1));
        struct model m={.d=&d,.buffer=data,.channel=ch,.desc_phys=base,.buf_phys=base+4096,
            .phy_active=&p.reg[0x981c/4],.phy_dp=&p.reg[0x000c/4],.phy_diag=&p.reg[0x8048/4],
            .phy_cr=&p.reg[0x0008/4],.phy_master=&p.master};
        m.regs[0x8048/4]=p.reg[0x8048/4];
        struct ar9287_phy_io pi={&p,p_safe,p_prepared,p_read,p_write,p_delay,p_isolate};
        struct ar9287_rx_io ri={&m,mguard,mread,mwrite,mmaster,mdrained,marena,mwait};
        struct ar9287_phy_result cal;struct ar9287_phy_trace pt;
        struct ar9287_scan_result out;struct ar9287_rx_trace rt;
        assert(ar9287_phy_rx_session(&rom,ch,&pi,&ri,&b,&d,buf,3,&cal,&pt,&out,&rt));
        assert(out.count==1&&out.aps[0].channel==ch&&p.active_count==ch&&p.stop_count==ch);
        assert(!p.master&&!p.reg[0x000c/4]&&!p.reg[0x981c/4]&&p.reg[0x8048/4]==0x0200003e);
        assert(ar9287_series_record(&series,ch,&cal,&pt,&out,&rt));
    }
    struct ar9287_scan_result final;
    assert(ar9287_series_publish(&series,&final)&&final.count==13&&final.saturated==13);
    puts("PASS: 13 consecutive cold PHY/RX sessions with retained register state and distinct DMA addresses");
}
struct survey_model { unsigned calls,fail_ch,bad_trace; };
static int campaign_rx(void *v,const struct ar9287_rom *rom,unsigned ch,unsigned mask,
    struct ar9287_phy_result *cal,struct ar9287_phy_trace *pt,
    struct ar9287_scan_result *result,struct ar9287_rx_trace *rt){
    struct survey_model *m=v;
    assert(mask==ar9287_passive_mask(rom)&&ch==++m->calls);
    assert(ar9287_channel_plan(rom,ch,&cal->channel));
    cal->agc_done=cal->nf_done=cal->iq_factory=1;
    struct ar9287_board board;assert(ar9287_board_decode(rom,&board));
    memcpy(cal->iq,board.iq_factory,sizeof(cal->iq));
    *pt=(struct ar9287_phy_trace){.phase=AR_PHY_DONE,.isolated=1,.rf_released=1,
        .phy_inactive=1,.rx_verified=1};
    *rt=(struct ar9287_rx_trace){.phase=AR_RX_DONE,.isolated=1,.stopped=1};
    if(ch==m->fail_ch){
        pt->phase=AR_PHY_RECEIVE;rt->phase=AR_RX_STOP;rt->reg=8;rt->observed=4;
        rt->quarantine=1;return 0;
    }
    if(ch==m->bad_trace)pt->phy_inactive=0;
    result->count=result->accepted=1;
    result->aps[0]=(struct ar9287_ap){.bssid={2,1,2,3,4,5},.ssid={'A'},.ssid_len=1,.channel=ch};
    return 1;
}
static void campaign(void){
    struct ar9287_rom rom;seed(&rom,0);
    assert(ar9287_passive_mask(&rom)==0x7ff);
    byte(&rom,197,172);assert(ar9287_passive_mask(&rom)==0x1fff);
    struct ar9287_campaign c={0};struct survey_model m={0};struct ar9287_scan_result out={.count=19};
    assert(ar9287_campaign_start(&rom,&c)&&!ar9287_campaign_start(&rom,&c));
    for(unsigned ch=1;ch<=13;ch++){
        assert(!ar9287_series_publish(&c.series,&out)&&out.count==19);
        assert(ar9287_campaign_step(&rom,&c,campaign_rx,&m)==(ch==13?AR_CAMPAIGN_DONE:AR_CAMPAIGN_RUNNING));
        assert(c.channel==ch&&c.attempted==ch&&m.calls==ch);
    }
    assert(ar9287_series_publish(&c.series,&out)&&out.count==13);
    assert(ar9287_campaign_step(&rom,&c,campaign_rx,&m)==AR_CAMPAIGN_DONE&&m.calls==13);
    assert(!ar9287_campaign_start(&rom,&c));
    for(unsigned fail=1;fail<=13;fail++){
        c=(struct ar9287_campaign){0};m=(struct survey_model){.fail_ch=fail};
        assert(ar9287_campaign_start(&rom,&c));
        while(c.state==AR_CAMPAIGN_RUNNING)ar9287_campaign_step(&rom,&c,campaign_rx,&m);
        assert(c.state==AR_CAMPAIGN_FAILED&&m.calls==fail&&c.rx.reg==8&&c.rx.observed==4);
        assert(!c.series.cache.count&&!ar9287_series_publish(&c.series,&out));
        assert(ar9287_campaign_step(&rom,&c,campaign_rx,&m)==AR_CAMPAIGN_FAILED&&m.calls==fail);
    }
    c=(struct ar9287_campaign){0};m=(struct survey_model){.bad_trace=2};
    assert(ar9287_campaign_start(&rom,&c));
    assert(ar9287_campaign_step(&rom,&c,campaign_rx,&m)==AR_CAMPAIGN_RUNNING);
    assert(ar9287_campaign_step(&rom,&c,campaign_rx,&m)==AR_CAMPAIGN_FAILED&&!c.series.cache.count);
    c=(struct ar9287_campaign){0};m=(struct survey_model){0};
    assert(ar9287_campaign_start(&rom,&c));
    assert(ar9287_campaign_step(&rom,&c,campaign_rx,&m)==AR_CAMPAIGN_RUNNING);
    ar9287_campaign_cancel(&c);assert(!c.series.cache.count&&!ar9287_series_publish(&c.series,&out));
    assert(ar9287_campaign_step(&rom,&c,campaign_rx,&m)==AR_CAMPAIGN_FAILED&&m.calls==1);
    c=(struct ar9287_campaign){0};assert(ar9287_campaign_start(&rom,&c));
    rom.regulatory[0]=0x64;assert(!ar9287_passive_mask(&rom));
    assert(ar9287_campaign_step(&rom,&c,campaign_rx,&m)==AR_CAMPAIGN_FAILED&&m.calls==1);
    c=(struct ar9287_campaign){0};assert(!ar9287_campaign_start(&rom,&c));
    rom.regulatory[0]=0x65;rom.regulatory[1]=0;assert(!ar9287_passive_mask(&rom));
    puts("PASS: exact Acer passive policy, all 13 channels, per-channel abort, cancellation, policy change and no stale results");
}
enum prep_fault { PREP_OK, PREP_NO_OWN, PREP_ACTIVE, PREP_REV, PREP_TIMEOUT,
    PREP_WAKE_IGNORED, PREP_AHB_IGNORED, PREP_ASSERT_IGNORED, PREP_RELEASE_STUCK,
    PREP_PLL_IGNORED, PREP_CLK_IGNORED, PREP_LOST, PREP_POST_ACTIVE, PREP_ISOLATE };
struct prep_model {
    uint32_t rev,rtc,cause,rc,mac,pll,clk,wake;
    unsigned writes,waits,isolations,fault;
};
static int prep_safe(void *arg){
    struct prep_model *m=arg;
    return m->fault!=PREP_NO_OWN&&!(m->fault==PREP_LOST&&m->writes>=2);
}
static int prep_idle(void *arg){
    struct prep_model *m=arg;
    return m->fault!=PREP_ACTIVE&&!(m->fault==PREP_POST_ACTIVE&&m->writes);
}
static int prep_read(void *arg,unsigned reg,uint32_t *v){
    struct prep_model *m=arg;
    switch(reg){
    case 0x4020:*v=m->rev;break;case 0x7044:*v=m->rtc;break;
    case 0x4028:*v=m->cause;break;case 0x4000:*v=m->rc;break;
    case 0x7000:*v=m->mac;break;case 0x7014:*v=m->pll;break;
    case 0x7048:*v=m->clk;break;case 0x704c:*v=m->wake;break;
    default:assert(0);return 0;
    }
    return 1;
}
static int prep_write(void *arg,unsigned reg,uint32_t v){
    struct prep_model *m=arg;
    assert(prep_safe(arg));
    switch(reg){
    case 0x704c:assert(v==3);if(m->fault!=PREP_WAKE_IGNORED)m->wake=v;break;
    case 0x4000:
        assert(v<=1&&m->wake==3);
        if(m->fault!=PREP_AHB_IGNORED)m->rc=v;
        break;
    case 0x7000:
        assert(v<=1&&m->rc==1);
        if(!((v&&m->fault==PREP_ASSERT_IGNORED)||(!v&&m->fault==PREP_RELEASE_STUCK)))m->mac=v;
        break;
    case 0x7014:assert(!m->mac&&!m->rc&&v==0x142c);if(m->fault!=PREP_PLL_IGNORED)m->pll=v;break;
    case 0x7048:assert(v==2&&m->pll==0x142c);if(m->fault!=PREP_CLK_IGNORED)m->clk=v;break;
    default:assert(0);return 0;
    }
    m->writes++;return 1;
}
static int prep_wait(void *arg){struct prep_model *m=arg;m->waits++;return 1;}
static int prep_isolate(void *arg){struct prep_model *m=arg;m->isolations++;return m->fault!=PREP_ISOLATE;}
static void reset_prepare(void){
    for(unsigned fault=PREP_OK;fault<=PREP_ISOLATE;fault++){
        struct prep_model m={.rev=0x001812ff,.rtc=2,.fault=fault};
        if(fault==PREP_REV)m.rev=0x001813ff;
        if(fault==PREP_TIMEOUT)m.cause=0x3000;
        struct ar9287_reset_io io={&m,prep_safe,prep_idle,prep_read,prep_write,prep_wait,prep_isolate};
        struct ar9287_reset_trace t;
        int ok=ar9287_reset_prepare(&io,&t);
        if(fault==PREP_OK){
            assert(ok&&t.phase==AR_PREP_DONE&&t.isolated&&!t.quarantine&&m.writes==8&&m.waits==3);
            assert(m.pll==0x142c&&m.clk==2&&!m.mac&&!m.rc);
        }else{
            assert(!ok&&t.quarantine);
            if(fault<=PREP_TIMEOUT)assert(t.phase==AR_PREP_PREFLIGHT&&!m.writes);
            else assert(m.isolations);
            if(fault==PREP_ASSERT_IGNORED)assert(t.phase==AR_PREP_MAC_ASSERT&&t.reg==0x7000);
            if(fault==PREP_RELEASE_STUCK)assert(t.phase==AR_PREP_MAC_RELEASE&&t.reg==0x7000&&t.observed==1);
            if(fault==PREP_PLL_IGNORED)assert(t.phase==AR_PREP_PLL&&t.reg==0x7014&&t.observed==0);
            if(fault==PREP_LOST)assert(m.writes==2);
            if(fault==PREP_ISOLATE)assert(!t.isolated);
        }
    }
    puts("PASS: AR9287 inactive reset/PLL sequence, exact SREV and 13 refusal fixtures");
}
int main(void){beacons();handshake_rx();fresh_beacon();auth_response();rings();board();ofdm_power();ofdm_table();olpc_reference();olpc_stage();ht20_power();mac_timing();station_stage();join_stage();ini_executor();radio();survey();executor();tail_pressure();channels();phy_executor();cold_phy_executor();first_phy();acer_nf_fixture();cold_rx_session();series();campaign();consecutive_sessions();reset_prepare();puts("AR9287 finite RX burst, malformed frames, FCS and beacon cache tests passed");return 0;}
