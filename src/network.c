#include "network.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/etharp.h"
#include "lwip/inet_chksum.h"
#include "lwip/udp.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/timeouts.h"
#include "lwip/sys.h"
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
static void network_init_once(void){
    static int initialized;
    if(!initialized){lwip_init();initialized=1;}
}

#define LINK_FRAME_MAX 1514
#define LINK_RX_BUDGET 16
static struct {
    struct network_link driver;
    struct netif iface;
    enum network_link_state state;
    uint32_t started, timeout;
    int attached, failed;
    ip_addr_t previous_dns[DNS_MAX_SERVERS];
    uint8_t tx[LINK_FRAME_MAX], rx[LINK_FRAME_MAX];
} link_session;

static err_t link_tx(struct netif *n,struct pbuf *p){
    (void)n;
    if(link_session.failed)return ERR_IF;
    if(p->tot_len<14||p->tot_len>sizeof(link_session.tx))return ERR_BUF;
    if(pbuf_copy_partial(p,link_session.tx,p->tot_len,0)!=p->tot_len)return ERR_BUF;
    if(link_session.driver.send(link_session.driver.context,link_session.tx,p->tot_len)!=0){
        link_session.failed=1;return ERR_IF;
    }
    return ERR_OK;
}
static err_t link_init(struct netif *n){
    n->name[0]='n';n->name[1]='l';
    n->output=etharp_output;n->linkoutput=link_tx;n->mtu=1500;n->hwaddr_len=6;
    memcpy(n->hwaddr,link_session.driver.mac,6);
    n->flags=NETIF_FLAG_BROADCAST|NETIF_FLAG_ETHARP|NETIF_FLAG_ETHERNET;
    return ERR_OK;
}
void network_link_stop(void){
    if(link_session.attached){
        dhcp_stop(&link_session.iface);dhcp_cleanup(&link_session.iface);
        netif_set_down(&link_session.iface);netif_set_link_down(&link_session.iface);
        netif_remove(&link_session.iface);
        for(unsigned i=0;i<DNS_MAX_SERVERS;i++)dns_setserver((u8_t)i,&link_session.previous_dns[i]);
    }
    memset(&link_session,0,sizeof(link_session));
}
static enum network_link_state link_fail(void){
    /* Do not attempt further transmission after a driver failure/timeout. */
    link_session.failed=1;
    network_link_stop();link_session.state=NETWORK_LINK_FAILED;
    return link_session.state;
}
int network_link_start(const struct network_link *link,uint32_t timeout_ms){
    if(!link||!link->send||!link->recv||!timeout_ms||timeout_ms>60000||
       (link->mac[0]&1)||link_session.attached)return 0;
    unsigned mac_bits=0;
    for(unsigned i=0;i<6;i++)mac_bits|=link->mac[i];
    if(!mac_bits)return 0;
    network_init_once();
    memset(&link_session,0,sizeof(link_session));
    link_session.driver=*link;
    link_session.started=sys_now();link_session.timeout=timeout_ms;
    ip4_addr_t zero;ip4_addr_set_zero(&zero);
    if(!netif_add(&link_session.iface,&zero,&zero,&zero,NULL,link_init,ethernet_input)){
        link_fail();return 0;
    }
    link_session.attached=1;link_session.state=NETWORK_LINK_WAITING;
    for(unsigned i=0;i<DNS_MAX_SERVERS;i++)link_session.previous_dns[i]=*dns_getserver((u8_t)i);
    netif_set_up(&link_session.iface);netif_set_link_up(&link_session.iface);
    if(dhcp_start(&link_session.iface)!=ERR_OK||link_session.failed){link_fail();return 0;}
    return 1;
}
enum network_link_state network_link_poll(struct network_lease *lease){
    if(lease)memset(lease,0,sizeof(*lease));
    if(!link_session.attached)return link_session.state;
    if(link_session.failed)return link_fail();
    if(link_session.state==NETWORK_LINK_WAITING&&
       (uint32_t)(sys_now()-link_session.started)>=link_session.timeout)return link_fail();
    for(unsigned i=0;i<LINK_RX_BUDGET;i++){
        int length=link_session.driver.recv(link_session.driver.context,link_session.rx,sizeof(link_session.rx));
        if(length<0||length>(int)sizeof(link_session.rx))return link_fail();
        if(!length)break;
        if(length<14)continue;
        struct pbuf *p=pbuf_alloc(PBUF_RAW,(u16_t)length,PBUF_POOL);
        if(!p)return link_fail();
        if(pbuf_take(p,link_session.rx,(u16_t)length)!=ERR_OK){pbuf_free(p);return link_fail();}
        if(link_session.iface.input(p,&link_session.iface)!=ERR_OK)pbuf_free(p);
        if(link_session.failed)return link_fail();
    }
    sys_check_timeouts();
    if(link_session.failed)return link_fail();
    if(dhcp_supplied_address(&link_session.iface)){
        link_session.state=NETWORK_LINK_LEASED;
        if(lease){
            memcpy(lease->address,&netif_ip4_addr(&link_session.iface)->addr,4);
            memcpy(lease->mask,&netif_ip4_netmask(&link_session.iface)->addr,4);
            memcpy(lease->gateway,&netif_ip4_gw(&link_session.iface)->addr,4);
        }
    }else if(link_session.state==NETWORK_LINK_LEASED){
        link_session.state=NETWORK_LINK_WAITING;link_session.started=sys_now();
    }
    return link_session.state;
}

unsigned network_selftest(void){
    /* Do not run the isolated tester while a native link session is attached. */
    if(link_session.attached)return 0;
    network_init_once();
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
