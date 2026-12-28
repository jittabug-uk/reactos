#include "network.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/etharp.h"
#include "lwip/inet_chksum.h"
#include "lwip/udp.h"
#include "lwip/dhcp.h"
#include "netif/ethernet.h"
#include <string.h>

static const uint8_t localmac[6]={0x02,0x4e,0x49,0x4e,0x4a,0x41};
static const uint8_t peermac[6]={0x02,0x4e,0x49,0x4e,0x4a,0x42};
static const uint8_t localip[4]={192,0,2,2},peerip[4]={192,0,2,1};
static struct netif testif;
static uint8_t captured[1536];
static unsigned captured_len,tx_count,udp_received;
static uint16_t be16(const uint8_t *p){return (uint16_t)((unsigned)p[0]<<8|p[1]);}
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static void checksum(uint8_t *dst,const void *p,uint16_t n){
    uint16_t sum=inet_chksum(p,n);
    memcpy(dst,&sum,sizeof(sum));
}
static err_t virtual_tx(struct netif *n,struct pbuf *p){
    (void)n;
    if(p->tot_len>sizeof(captured))return ERR_BUF;
    captured_len=pbuf_copy_partial(p,captured,p->tot_len,0);
    tx_count++;
    return ERR_OK;
}
static err_t virtual_init(struct netif *n){
    n->name[0]='n';n->name[1]='j';n->output=etharp_output;
    n->linkoutput=virtual_tx;n->mtu=1500;n->hwaddr_len=6;
    memcpy(n->hwaddr,localmac,6);
    n->flags=NETIF_FLAG_BROADCAST|NETIF_FLAG_ETHARP|NETIF_FLAG_ETHERNET;
    return ERR_OK;
}
static int inject(const uint8_t *buf,uint16_t length){
    struct pbuf *p=pbuf_alloc(PBUF_RAW,length,PBUF_POOL);
    if(!p)return 0;
    if(pbuf_take(p,buf,length)!=ERR_OK){pbuf_free(p);return 0;}
    if(testif.input(p,&testif)!=ERR_OK){pbuf_free(p);return 0;}
    return 1;
}
static void ethernet_header(uint8_t *p,const uint8_t *to,unsigned type){
    memcpy(p,to,6);memcpy(p+6,peermac,6);put16(p+12,type);
}
static void ipv4_header(uint8_t *p,unsigned protocol,unsigned length){
    p[0]=0x45;put16(p+2,length);p[8]=64;p[9]=(uint8_t)protocol;
    memcpy(p+12,peerip,4);memcpy(p+16,localip,4);checksum(p+10,p,20);
}
static void udp_rx(void *arg,struct udp_pcb *pcb,struct pbuf *p,const ip_addr_t *addr,u16_t port){
    uint8_t b[4];
    (void)arg;(void)pcb;
    ip4_addr_t peer;IP4_ADDR(&peer,192,0,2,1);
    if(port==4321&&ip_addr_cmp(addr,&peer)&&p->tot_len==4&&
       pbuf_copy_partial(p,b,4,0)==4&&!memcmp(b,"NJIP",4))udp_received++;
    pbuf_free(p);
}
unsigned network_selftest(void){
    static int initialized;
    if(!initialized){lwip_init();initialized=1;}
    unsigned result=0;
    ip4_addr_t ip,mask,gw;
    IP4_ADDR(&ip,192,0,2,2);IP4_ADDR(&mask,255,255,255,0);IP4_ADDR(&gw,192,0,2,1);
    memset(&testif,0,sizeof(testif));
    if(!netif_add(&testif,&ip,&mask,&gw,NULL,virtual_init,ethernet_input))return 0;
    netif_set_up(&testif);netif_set_link_up(&testif);
    uint8_t frame[60]={0};static const uint8_t broadcast[6]={255,255,255,255,255,255};
    ethernet_header(frame,broadcast,0x0806);
    uint8_t *a=frame+14;put16(a,1);put16(a+2,0x0800);a[4]=6;a[5]=4;
    put16(a+6,1);memcpy(a+8,peermac,6);memcpy(a+14,peerip,4);memcpy(a+24,localip,4);
    tx_count=captured_len=0;
    if(inject(frame,42)&&tx_count==1&&captured_len>=42&&
       !memcmp(captured,peermac,6)&&!memcmp(captured+6,localmac,6)&&
       be16(captured+12)==0x0806&&be16(captured+20)==2&&
       !memcmp(captured+22,localmac,6)&&!memcmp(captured+28,localip,4)&&
       !memcmp(captured+32,peermac,6)&&!memcmp(captured+38,peerip,4))result|=NET_TEST_ARP;
    memset(frame,0,sizeof(frame));ethernet_header(frame,localmac,0x0800);
    ipv4_header(frame+14,1,32);
    uint8_t *icmp=frame+34;icmp[0]=8;put16(icmp+4,1234);put16(icmp+6,1);
    memcpy(icmp+8,"NINJ",4);checksum(icmp+2,icmp,12);
    tx_count=captured_len=0;
    if(inject(frame,46)&&tx_count==1&&captured_len>=46&&be16(captured+12)==0x0800&&
       !memcmp(captured,peermac,6)&&captured[23]==1&&captured[34]==0&&
       inet_chksum(captured+14,20)==0&&inet_chksum(captured+34,12)==0&&
       be16(captured+38)==1234&&!memcmp(captured+42,"NINJ",4))result|=NET_TEST_ICMP;
    frame[45]^=1;tx_count=0;if(inject(frame,46)&&!tx_count)result|=NET_TEST_BAD_CHECKSUM;
    struct udp_pcb *pcb=udp_new();
    if(pcb){
        if(udp_bind(pcb,&ip,1234)==ERR_OK){
            udp_recv(pcb,udp_rx,NULL);
            memset(frame,0,sizeof(frame));ethernet_header(frame,localmac,0x0800);
            ipv4_header(frame+14,17,32);
            put16(frame+34,4321);put16(frame+36,1234);put16(frame+38,12);memcpy(frame+42,"NJIP",4);
            udp_received=0;
            if(inject(frame,46)&&udp_received==1)result|=NET_TEST_UDP;
        }
        udp_remove(pcb);
    }
    /* Exercise the actual DHCP client creating a broadcast DISCOVER, without
       packet transmission on a real network or assigning any address. */
    ip4_addr_t zero;ip4_addr_set_zero(&zero);netif_set_addr(&testif,&zero,&zero,&zero);
    tx_count=captured_len=0;
    if(dhcp_start(&testif)==ERR_OK&&tx_count==1&&captured_len>=14+20+8+240&&
       !memcmp(captured,broadcast,6)&&be16(captured+12)==0x0800&&
       captured[23]==17&&be16(captured+34)==68&&be16(captured+36)==67&&
       captured[42]==1&&!memcmp(captured+42+28,localmac,6)&&
       !memcmp(captured+42+236,"\x63\x82\x53\x63",4)){
        unsigned i=42+240;
        while(i<captured_len){unsigned opt=captured[i++];if(opt==255)break;if(!opt)continue;
            if(i>=captured_len)break;
            unsigned len=captured[i++];
            if(len>captured_len-i)break;
            if(opt==53&&len==1&&captured[i]==1){result|=NET_TEST_DHCP;break;}
            i+=len;
        }
    }
    dhcp_stop(&testif);dhcp_cleanup(&testif);netif_set_down(&testif);netif_remove(&testif);
    return result;
}
