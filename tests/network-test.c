#include "network.h"
#include "bcm57785-rings.h"
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "lwip/inet_chksum.h"
#include "lwip/dns.h"
static uint32_t now=1;
uint32_t sys_now(void){return now;}
uint32_t ninja_net_rand(void){return UINT32_C(0x4e494e4a);}
void ninja_net_assert(const char *message){fprintf(stderr,"lwIP ASSERT: %s\n",message);abort();}
/* A standalone DHCP server fixture: all traffic stays in host RAM. It
 * consumes real client frames and returns matching OFFER and ACK frames. */
static const uint8_t client_mac[]={2,1,2,3,4,5};
static const uint8_t server_mac[]={2,6,7,8,9,10};
static const uint8_t address[]={10,0,2,15},gateway[]={10,0,2,2},mask[]={255,255,255,0};
struct peer {
    uint8_t frame[600];
    size_t length;
    unsigned discover,request,arp,send_count,recv_count;
    int silent,tx_fault,rx_fault,oversized,flood;
};
static unsigned get16(const uint8_t *p){return (unsigned)p[0]*256+p[1];}
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static unsigned dhcp_type(const uint8_t *p,size_t length){
    if(length<282||get16(p+12)!=0x0800||p[23]!=17||
       get16(p+34)!=68||get16(p+36)!=67||p[42]!=1||
       memcmp(p+70,client_mac,6)||memcmp(p+278,"\x63\x82\x53\x63",4))return 0;
    for(size_t i=282;i<length;){
        unsigned opt=p[i++];if(opt==255)break;if(!opt)continue;
        if(i>=length)break;
        unsigned len=p[i++];if(len>length-i)break;
        if(opt==53&&len==1)return p[i];
        i+=len;
    }
    return 0;
}
static void reply(struct peer *peer,const uint8_t *request,unsigned kind){
    uint8_t *p=peer->frame;
    memset(p,0,sizeof(peer->frame));
    memset(p,255,6);memcpy(p+6,server_mac,6);put16(p+12,0x0800);
    uint8_t *ip=p+14,*udp=p+34,*bootp=p+42;
    ip[0]=0x45;ip[8]=64;ip[9]=17;
    memcpy(ip+12,gateway,4);memset(ip+16,255,4);
    put16(udp,67);put16(udp+2,68);
    bootp[0]=2;bootp[1]=1;bootp[2]=6;
    memcpy(bootp+4,request+46,4); /* xid */
    memcpy(bootp+16,address,4);memcpy(bootp+20,gateway,4);
    memcpy(bootp+28,client_mac,6);memcpy(bootp+236,"\x63\x82\x53\x63",4);
    uint8_t opts[]={53,1,(uint8_t)kind,54,4,10,0,2,2,51,4,0,0,14,16,
                    1,4,255,255,255,0,3,4,10,0,2,2,6,4,10,0,2,3,255};
    memcpy(bootp+240,opts,sizeof(opts));
    /* Minimum 300-byte BOOTP payload; zero padding after end option. */
    peer->length=342;
    put16(ip+2,328);put16(udp+4,308);
    uint16_t sum=inet_chksum(ip,20);memcpy(ip+10,&sum,2);
}
static int peer_send(void *ctx,const uint8_t *p,size_t length){
    struct peer *peer=ctx;
    peer->send_count++;
    if(peer->tx_fault)return -1;
    if(length>=42&&get16(p+12)==0x0806)peer->arp++;
    unsigned type=dhcp_type(p,length);
    if(type==1||type==3){
        static const uint8_t broadcast[]={255,255,255,255,255,255};
        assert(!memcmp(p,broadcast,6)&&!memcmp(p+6,client_mac,6));
    }
    if(type==1){peer->discover++;if(!peer->silent)reply(peer,p,2);}
    if(type==3){peer->request++;if(!peer->silent)reply(peer,p,5);}
    return 0;
}
static int peer_recv(void *ctx,uint8_t *p,size_t capacity){
    struct peer *peer=ctx;
    peer->recv_count++;
    if(peer->rx_fault)return -1;
    if(peer->oversized)return (int)capacity+1;
    if(peer->flood){p[0]=0;return 1;}
    if(peer->length>capacity)return -1;
    size_t length=peer->length;
    memcpy(p,peer->frame,length);peer->length=0;
    return (int)length;
}
static struct network_link make_link(struct peer *p){
    struct network_link link={.context=p,.send=peer_send,.recv=peer_recv};
    memcpy(link.mac,client_mac,6);return link;
}
static void test_link(void){
    struct network_lease lease;
    struct peer p={0};struct network_link link=make_link(&p);
    assert(network_link_poll(&lease)==NETWORK_LINK_IDLE);
    assert(!network_link_start(&link,0));
    link.mac[0]|=1;assert(!network_link_start(&link,1000));link=make_link(&p);
    ip_addr_t old_dns,leased_dns;
    IP4_ADDR(&old_dns,192,0,2,53);IP4_ADDR(&leased_dns,10,0,2,3);
    dns_setserver(0,&old_dns);
    assert(network_link_start(&link,15000));
    assert(!network_link_start(&link,15000));
    assert(network_selftest()==0);
    for(unsigned i=0;i<140;i++){
        now+=100;
        if(network_link_poll(&lease)==NETWORK_LINK_LEASED)break;
    }
    printf("DHCP fixture: discover=%u request=%u ARP=%u leased address=%u.%u.%u.%u\n",
           p.discover,p.request,p.arp,lease.address[0],lease.address[1],lease.address[2],lease.address[3]);
    assert(network_link_poll(&lease)==NETWORK_LINK_LEASED);
    assert(p.discover&&p.request&&p.arp);
    assert(!memcmp(lease.address,address,4)&&!memcmp(lease.mask,mask,4)&&!memcmp(lease.gateway,gateway,4));
    assert(ip_addr_cmp(dns_getserver(0),&leased_dns));
    network_link_stop();
    assert(ip_addr_cmp(dns_getserver(0),&old_dns));
    assert(network_link_poll(&lease)==NETWORK_LINK_IDLE);
    p=(struct peer){.silent=1};link=make_link(&p);
    now=UINT32_MAX-200;
    assert(network_link_start(&link,500));
    now+=400;assert(network_link_poll(&lease)==NETWORK_LINK_WAITING);
    now+=100;assert(network_link_poll(&lease)==NETWORK_LINK_FAILED);
    assert(!memcmp(&lease,&(struct network_lease){0},sizeof(lease)));
    network_link_stop();
    p=(struct peer){.silent=1,.tx_fault=1};link=make_link(&p);
    assert(!network_link_start(&link,1000));
    assert(network_link_poll(&lease)==NETWORK_LINK_FAILED);
    network_link_stop();
    p=(struct peer){.silent=1,.rx_fault=1};link=make_link(&p);
    assert(network_link_start(&link,1000));
    assert(network_link_poll(&lease)==NETWORK_LINK_FAILED);
    network_link_stop();
    p=(struct peer){.silent=1,.oversized=1};link=make_link(&p);
    assert(network_link_start(&link,1000));
    assert(network_link_poll(&lease)==NETWORK_LINK_FAILED);
    network_link_stop();
    p=(struct peer){.silent=1,.flood=1};link=make_link(&p);
    assert(network_link_start(&link,1000));
    assert(network_link_poll(&lease)==NETWORK_LINK_WAITING);
    assert(p.recv_count==16);
    network_link_stop();
    puts("PASS: native Ethernet callback API, full DHCP lease, ARP probe, timeout across clock wrap, driver faults, and bounded RX");
}
/* Exercise the actual lwIP DHCP exchange over the new BCM descriptor
 * transport. The RAM-only NIC model completes DMA and mailbox indices;
 * it is NOT a hardware emulator or evidence of physical Ethernet. */
static struct bcm_dma bcm_dma_fixture;
static struct bcm_rings bcm_rings_fixture;
struct bcm_peer {
    struct peer peer;
    struct bcm_snapshot indices;
    unsigned rx_prod,ret_cons;
};
static int bcm_peer_snapshot(void *ctx,struct bcm_snapshot *s){
    struct bcm_peer *p=ctx;*s=p->indices;return 1;
}
static int bcm_peer_bell(void *ctx,enum bcm_mailbox mb,unsigned index){
    struct bcm_peer *p=ctx;
    if(mb==BCM_RX_PRODUCER){p->rx_prod=index;return 1;}
    if(mb==BCM_RETURN_CONSUMER){p->ret_cons=index;return 1;}
    if(mb!=BCM_TX_PRODUCER)return 0;
    while(p->indices.tx_cons!=index){
        unsigned slot=p->indices.tx_cons;
        struct bcm_tx_bd *d=&bcm_dma_fixture.tx[slot];
        unsigned n=d->len_flags>>16;
        assert(n>=60&&n<=1514&&(d->len_flags&4));
        assert(d->addr_lo==0x400000+offsetof(struct bcm_dma,tx_buf)+slot*BCM_BUF_BYTES);
        if(peer_send(&p->peer,bcm_dma_fixture.tx_buf[slot],n))return 0;
        p->indices.tx_cons=(slot+1)%BCM_TX_COUNT;
        if(!p->peer.length)continue;
        unsigned rx=p->indices.rx_cons,ret=p->indices.ret_prod;
        assert(rx!=p->rx_prod&&(ret+1)%BCM_RX_COUNT!=p->ret_cons);
        struct bcm_rx_bd b=bcm_dma_fixture.rx[rx];
        unsigned id=b.index_len>>16;
        assert(b.type_flags==4&&(b.index_len&0xffff)==BCM_RX_DMA_BYTES);
        assert(id<BCM_RX_BUFFERS&&b.addr_lo==0x400000+offsetof(struct bcm_dma,rx_buf)+id*BCM_BUF_BYTES);
        assert(p->peer.length+4<=BCM_RX_DMA_BYTES);
        memcpy(bcm_dma_fixture.rx_buf[id],p->peer.frame,p->peer.length);
        memset(bcm_dma_fixture.rx_buf[id]+p->peer.length,0,4);
        b.index_len=(id<<16)|(uint32_t)(p->peer.length+4);
        b.type_flags=4;
        bcm_dma_fixture.ret[ret]=b;
        p->peer.length=0;
        p->indices.rx_cons=(rx+1)%BCM_RX_COUNT;
        p->indices.ret_prod=(ret+1)%BCM_RX_COUNT;
    }
    return 1;
}
static void test_bcm_link(void){
    struct bcm_peer p={0};
    struct bcm_ring_io io={&p,bcm_peer_snapshot,bcm_peer_bell};
    struct network_link link;
    struct network_lease lease;
    assert(bcm_rings_prepare(&bcm_rings_fixture,&bcm_dma_fixture,0x400000,&io));
    assert(bcm_rings_link(&bcm_rings_fixture,client_mac,&link));
    assert(network_link_start(&link,15000));
    for(unsigned i=0;i<140;i++){
        now+=100;
        if(network_link_poll(&lease)==NETWORK_LINK_LEASED)break;
    }
    assert(network_link_poll(&lease)==NETWORK_LINK_LEASED);
    assert(p.peer.discover&&p.peer.request&&p.peer.arp);
    assert(!memcmp(lease.address,address,4)&&!memcmp(lease.gateway,gateway,4));
    assert(bcm_rings_poll(&bcm_rings_fixture));
    assert(bcm_rings_fixture.tx_completed==bcm_rings_fixture.tx_submitted&&bcm_rings_fixture.rx_delivered>=2);
    network_link_stop();bcm_rings_detach(&bcm_rings_fixture);
    puts("PASS: BCM57785 RAM descriptor transport carries real lwIP DHCP exchange");
}
int main(void){
    unsigned expected=NET_TEST_ARP|NET_TEST_ICMP|NET_TEST_BAD_CHECKSUM|NET_TEST_UDP|NET_TEST_DHCP;
    for(unsigned i=0;i<5;i++){
        unsigned result=network_selftest();
        printf("Network protocol result: 0x%02x\n",result);
        assert(result==expected);
    }
    test_bcm_link();
    test_link();
    assert(network_selftest()==expected);
    puts("PASS: ReactOS-bundled lwIP real ARP, ICMP, bad checksum rejection, UDP and DHCP DISCOVER via isolated Ethernet");
}
