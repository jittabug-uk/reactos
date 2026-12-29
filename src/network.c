#include "network.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/etharp.h"
#include "lwip/inet_chksum.h"
#include "lwip/udp.h"
#include "lwip/raw.h"
#include "lwip/tcp.h"
#include "lwip/ip4.h"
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
    struct netif *previous_default;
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
/* One native operation at a time. DNS callback has stable storage and
 * cannot be cancelled by lwIP; do not reuse its request slot until the
 * resolver completes, even after a session disconnect. */
static struct {
    enum network_probe_kind kind;
    enum network_probe_state state;
    uint32_t start,timeout,nonce,elapsed;
    uint16_t sequence,port;
    ip_addr_t address;
    struct raw_pcb *raw;
    struct tcp_pcb *tcp;
    int resolving;
} probe;
static int dns_outstanding;
static uint16_t ping_sequence;
static void probe_finish(enum network_probe_state state){
    probe.state=state;probe.elapsed=sys_now()-probe.start;
}
void network_probe_cancel(void){
    if(probe.raw){raw_remove(probe.raw);probe.raw=NULL;}
    if(probe.tcp){struct tcp_pcb *p=probe.tcp;probe.tcp=NULL;tcp_err(p,NULL);tcp_abort(p);}
    probe.state=NETWORK_PROBE_IDLE;probe.resolving=0;
}
static int address_ok(const ip_addr_t *a){
    if(!a||!IP_IS_V4(a)||ip_addr_isany(a)||ip_addr_ismulticast(a))return 0;
    const ip4_addr_t *v=ip_2_ip4(a);
    return !ip4_addr_isbroadcast(v,&link_session.iface);
}
static u8_t ping_recv(void *arg,struct raw_pcb *pcb,struct pbuf *p,const ip_addr_t *from){
    (void)arg;(void)pcb;
    uint8_t header[60],icmp[12];
    if(probe.state!=NETWORK_PROBE_WAIT||probe.kind!=NETWORK_PROBE_PING||
       !ip_addr_cmp(from,&probe.address)||p->tot_len<32||
       pbuf_copy_partial(p,header,20,0)!=20)return 0;
    unsigned ihl=(header[0]&15u)*4u;
    if((header[0]>>4)!=4||ihl<20||ihl>60||p->tot_len!=ihl+sizeof(icmp)||
       pbuf_copy_partial(p,icmp,sizeof(icmp),(u16_t)ihl)!=sizeof(icmp)||
       icmp[0]!=0||icmp[1]!=0||be16(icmp+4)!=0x4e4au||
       be16(icmp+6)!=probe.sequence||memcmp(icmp+8,&probe.nonce,4)||
       inet_chksum(icmp,sizeof(icmp))!=0)return 0;
    probe_finish(NETWORK_PROBE_OK);pbuf_free(p);return 1;
}
static void tcp_probe_error(void *arg,err_t err){
    (void)arg;(void)err;probe.tcp=NULL;
    if(probe.state==NETWORK_PROBE_WAIT)probe_finish(NETWORK_PROBE_ERROR);
}
static err_t tcp_probe_connected(void *arg,struct tcp_pcb *p,err_t err){
    (void)arg;
    probe.tcp=NULL;probe_finish(err==ERR_OK?NETWORK_PROBE_OK:NETWORK_PROBE_ERROR);
    tcp_err(p,NULL);
    /* Reachability probe only: release the PCB immediately, no lingering FIN. */
    tcp_abort(p);return ERR_ABRT;
}
static void probe_launch(void){
    if(!address_ok(&probe.address)){probe_finish(NETWORK_PROBE_ERROR);return;}
    if(probe.kind==NETWORK_PROBE_DNS){probe_finish(NETWORK_PROBE_OK);return;}
    if(probe.kind==NETWORK_PROBE_TCP){
        probe.tcp=tcp_new_ip_type(IPADDR_TYPE_V4);
        if(!probe.tcp){probe_finish(NETWORK_PROBE_ERROR);return;}
        tcp_bind_netif(probe.tcp,&link_session.iface);tcp_err(probe.tcp,tcp_probe_error);
        if(tcp_connect(probe.tcp,&probe.address,probe.port,tcp_probe_connected)!=ERR_OK){
            struct tcp_pcb *p=probe.tcp;probe.tcp=NULL;tcp_err(p,NULL);tcp_abort(p);
            probe_finish(NETWORK_PROBE_ERROR);
        }
        return;
    }
    probe.raw=raw_new_ip_type(IPADDR_TYPE_V4,IP_PROTO_ICMP);
    if(!probe.raw){probe_finish(NETWORK_PROBE_ERROR);return;}
    raw_bind_netif(probe.raw,&link_session.iface);raw_recv(probe.raw,ping_recv,NULL);
    struct pbuf *p=pbuf_alloc(PBUF_IP,12,PBUF_RAM);
    uint8_t bytes[12]={8,0,0,0,0x4e,0x4a};
    probe.sequence=++ping_sequence;probe.nonce=sys_now()^((uint32_t)probe.sequence<<16);
    put16(bytes+6,probe.sequence);memcpy(bytes+8,&probe.nonce,4);
    checksum(bytes+2,bytes,sizeof(bytes));
    if(!p||pbuf_take(p,bytes,sizeof(bytes))!=ERR_OK||
       raw_sendto(probe.raw,p,&probe.address)!=ERR_OK)probe_finish(NETWORK_PROBE_ERROR);
    if(p)pbuf_free(p);
}
static void dns_probe_callback(const char *name,const ip_addr_t *ip,void *arg){
    (void)name;(void)arg;dns_outstanding=0;
    if(probe.state!=NETWORK_PROBE_WAIT||!probe.resolving)return;
    probe.resolving=0;
    if(!ip||link_session.state!=NETWORK_LINK_LEASED){probe_finish(NETWORK_PROBE_ERROR);return;}
    probe.address=*ip;probe_launch();
}
int network_probe_start(enum network_probe_kind kind,const char *host,uint16_t port,uint32_t timeout){
    if(link_session.state!=NETWORK_LINK_LEASED||probe.state==NETWORK_PROBE_WAIT||
       !host||!host[0]||!timeout||timeout>30000||kind<NETWORK_PROBE_DNS||kind>NETWORK_PROBE_TCP||
       (kind==NETWORK_PROBE_TCP&&!port))return 0;
    unsigned n=0;
    for(;host[n];n++){
        char c=host[n];
        if(n>=253||!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='-'))return 0;
    }
    ip_addr_t ip;int literal=ipaddr_aton(host,&ip);
    if(!literal&&dns_outstanding)return 0;
    network_probe_cancel();
    memset(&probe,0,sizeof(probe));probe.kind=kind;probe.port=port;
    probe.state=NETWORK_PROBE_WAIT;probe.start=sys_now();probe.timeout=timeout;
    if(literal){probe.address=ip;probe_launch();return 1;}
    probe.resolving=1;dns_outstanding=1;
    err_t e=dns_gethostbyname(host,&probe.address,dns_probe_callback,NULL);
    if(e!=ERR_INPROGRESS){
        dns_outstanding=0;probe.resolving=0;
        if(e==ERR_OK)probe_launch();else probe_finish(NETWORK_PROBE_ERROR);
    }
    return 1;
}
enum network_probe_state network_probe_get(struct network_probe_result *out){
    if(probe.state==NETWORK_PROBE_WAIT&&(uint32_t)(sys_now()-probe.start)>=probe.timeout){
        network_probe_cancel();probe_finish(NETWORK_PROBE_ERROR);
    }
    if(probe.state!=NETWORK_PROBE_WAIT&&probe.raw){raw_remove(probe.raw);probe.raw=NULL;}
    if(out){
        memset(out,0,sizeof(*out));out->state=probe.state;out->elapsed_ms=probe.elapsed;
        if(probe.state==NETWORK_PROBE_OK)memcpy(out->address,&ip_2_ip4(&probe.address)->addr,4);
    }
    return probe.state;
}
void network_link_stop(void){
    network_probe_cancel();
    if(link_session.attached){
        if(netif_default==&link_session.iface)netif_set_default(link_session.previous_default);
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
    link_session.previous_default=netif_default;netif_set_default(&link_session.iface);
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
            const ip_addr_t *dns=dns_getserver(0);
            if(IP_IS_V4(dns))memcpy(lease->dns,&ip_2_ip4(dns)->addr,4);
        }
    }else if(link_session.state==NETWORK_LINK_LEASED){
        network_probe_cancel();link_session.state=NETWORK_LINK_WAITING;link_session.started=sys_now();
    }
    (void)network_probe_get(NULL);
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

