#include "entropy.h"
#include "network.h"
#include "wifi-net.h"
#include "wifi-ccmp.h"
#include "wifi-crypto.h"
#include "ar9287-link.h"
#include "ar9287-tx.h"
#include "ar9287-scan.h"
#include "https.h"
void https_tests(void);
#include "bcm57785-rings.h"
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
int wifi_test_wrap(const uint8_t *,const uint8_t *,unsigned,uint8_t *);
int wifi_test_hmac(const uint8_t *,const uint8_t *,unsigned,uint8_t *);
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
    unsigned discover,request,arp,send_count,recv_count,ping,dns,tcp,tcp_data,udp_data,http_get,https_syn;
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
static void ip_reply(struct peer *peer,const uint8_t *req,unsigned proto,unsigned payload){
    uint8_t *p=peer->frame;memset(p,0,sizeof(peer->frame));
    memcpy(p,client_mac,6);memcpy(p+6,server_mac,6);put16(p+12,0x0800);
    p[14]=0x45;p[22]=64;p[23]=(uint8_t)proto;put16(p+16,20+payload);
    memcpy(p+26,req+30,4);memcpy(p+30,req+26,4);
    uint16_t sum=inet_chksum(p+14,20);memcpy(p+24,&sum,2);
    peer->length=34+payload;
}
static unsigned get32(const uint8_t *p){
    return ((unsigned)p[0]<<24)|((unsigned)p[1]<<16)|((unsigned)p[2]<<8)|p[3];
}
static void put32(uint8_t *p,unsigned v){
    p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;
}
static void tcp_payload_reply(struct peer *peer,const uint8_t *p,const uint8_t *payload,unsigned n,unsigned sent){
    assert(n<=400);
    ip_reply(peer,p,6,20+n);uint8_t *r=peer->frame+34;
    memcpy(r,p+36,2);memcpy(r+2,p+34,2);
    put32(r+4,43);put32(r+8,get32(p+38)+sent);
    r[12]=0x50;r[13]=0x18;put16(r+14,16384);memcpy(r+20,payload,n);
    uint8_t pseudo[432]={0};memcpy(pseudo,peer->frame+26,8);pseudo[9]=6;put16(pseudo+10,20+n);
    memcpy(pseudo+12,r,20+n);uint16_t sum=inet_chksum(pseudo,32+n);memcpy(r+16,&sum,2);
}
static void service_reply(struct peer *peer,const uint8_t *p,size_t length){
    static const uint8_t dns_ip[]={10,0,2,3};
    if(length>=42&&get16(p+12)==0x0806&&get16(p+20)==1&&
       (!memcmp(p+38,gateway,4)||!memcmp(p+38,dns_ip,4))){
        uint8_t *r=peer->frame;memset(r,0,sizeof(peer->frame));
        memcpy(r,client_mac,6);memcpy(r+6,server_mac,6);put16(r+12,0x0806);
        memcpy(r+14,p+14,6);put16(r+20,2);memcpy(r+22,server_mac,6);
        memcpy(r+28,p+38,4);memcpy(r+32,client_mac,6);memcpy(r+38,p+28,4);
        peer->length=42;return;
    }
    if(length<42||get16(p+12)!=0x0800||p[14]!=0x45)return;
    if(length>=46&&p[23]==1&&p[34]==8){
        peer->ping++;if(peer->silent)return;
        ip_reply(peer,p,1,12);uint8_t *r=peer->frame+34;
        memcpy(r,p+34,12);r[0]=0;r[2]=r[3]=0;
        uint16_t sum=inet_chksum(r,12);memcpy(r+2,&sum,2);
    }else if(p[23]==17&&get16(p+36)==53&&length>=54){
        peer->dns++;if(peer->silent)return;
        unsigned qlen=get16(p+38)-8;
        if(qlen<12||qlen>255||42+qlen>length)return;
        ip_reply(peer,p,17,8+qlen+16);uint8_t *r=peer->frame+34;
        put16(r,53);put16(r+2,get16(p+34));put16(r+4,8+qlen+16);
        memcpy(r+8,p+42,qlen);put16(r+10,0x8180);put16(r+14,1);
        const uint8_t answer[]={0xc0,0x0c,0,1,0,1,0,0,0,60,0,4,10,0,2,2};
        memcpy(r+8+qlen,answer,sizeof(answer));
    }else if(p[23]==6&&length>=54&&(p[47]&0x12)==2){
        peer->tcp++;if(get16(p+36)==443)peer->https_syn++;if(peer->silent)return;
        ip_reply(peer,p,6,20);uint8_t *r=peer->frame+34;
        memcpy(r,p+36,2);memcpy(r+2,p+34,2);r[7]=42;
        unsigned seq=((unsigned)p[38]<<24)|((unsigned)p[39]<<16)|((unsigned)p[40]<<8)|p[41];
        seq++;r[8]=(uint8_t)(seq>>24);r[9]=(uint8_t)(seq>>16);r[10]=(uint8_t)(seq>>8);r[11]=(uint8_t)seq;
        r[12]=0x50;r[13]=0x12;put16(r+14,16384);
        uint8_t pseudo[32]={0};memcpy(pseudo,peer->frame+26,8);pseudo[9]=6;pseudo[11]=20;
        memcpy(pseudo+12,r,20);uint16_t sum=inet_chksum(pseudo,sizeof(pseudo));memcpy(r+16,&sum,2);
    }else if(p[23]==6&&length>=54&&(p[47]&0x14)==0x10){
        unsigned th=(p[46]>>4)*4u,total=get16(p+16);
        if(th<20||total<20+th||14+total>length)return;
        unsigned sent=total-20-th;
        if(!sent)return;
        peer->tcp_data++;if(peer->silent)return;
        if(get16(p+36)==80){
            static const uint8_t reply[]="HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\nNINJA";
            static const uint8_t redir[]="HTTP/1.0 302 Found\r\nLocation: /CaseSensitive\r\nContent-Length: 0\r\n\r\n";
            if(sent>=14&&!memcmp(p+34+th,"GET /Redirect ",14))tcp_payload_reply(peer,p,redir,sizeof(redir)-1,sent);
            else {assert(sent>=19&&!memcmp(p+34+th,"GET /CaseSensitive ",19));
                peer->http_get++;tcp_payload_reply(peer,p,reply,sizeof(reply)-1,sent);}

        }else if(get16(p+36)==7){
            tcp_payload_reply(peer,p,p+34+th,sent,sent);
        }
    }else if(p[23]==17&&get16(p+36)==7){
        unsigned n=get16(p+38);
        if(n<8||n>400||34+n>length)return;
        peer->udp_data++;if(peer->silent)return;
        ip_reply(peer,p,17,n);uint8_t *r=peer->frame+34;
        put16(r,7);put16(r+2,get16(p+34));put16(r+4,n);memcpy(r+8,p+42,n-8);

    }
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
    if(!type)service_reply(peer,p,length);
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
static void check_probe(enum network_probe_kind kind,const char *host,uint16_t port,int ok){
    struct network_probe_result r;
    assert(network_probe_start(kind,host,port,3000));
    for(unsigned i=0;i<35&&network_probe_get(&r)==NETWORK_PROBE_WAIT;i++){
        now+=100;assert(network_link_poll(NULL)==NETWORK_LINK_LEASED);
    }
    assert(network_probe_get(&r)==(ok?NETWORK_PROBE_OK:NETWORK_PROBE_ERROR));
    if(ok)assert(!memcmp(r.address,gateway,4));
    network_probe_cancel();
}
static void http_parser(void){
    static const char good[]="HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nNINJA";
    size_t off=0,n=0;
    for(size_t i=0;i<sizeof(good)-1;i++)
        assert(network_http_decode((const uint8_t *)good,i,0,&off,&n)==0);
    assert(network_http_decode((const uint8_t *)good,sizeof(good)-1,0,&off,&n)==1&&n==5&&!memcmp(good+off,"NINJA",5));
    assert(network_http_decode((const uint8_t *)good,sizeof(good)-2,1,&off,&n)==-1);
    const char *bad[]={"HTTP/1.1 302 Found\r\n\r\n","HTTP/1.1 302 Found\r\nLocation: /x\r\nLocation: /y\r\nContent-Length: 0\r\n\r\n","HTTP/1.0 200 OK\r\nContent-Length: 4\r\nContent-Length: 4\r\n\r\n1234",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 9999999999999\r\n\r\n",
        "HTTP/1.0 200 OK\r\nContent-Length: 1\r\n\r\n12",
        "HTTP/1.0 200 OK\r\nContent-Encoding: gzip\r\n\r\nabc"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++)
        assert(network_http_decode((const uint8_t *)bad[i],strlen(bad[i]),1,&off,&n)==-1);
    static const char close[]="HTTP/1.0 200 OK\r\nServer: test\r\n\r\nabc";
    assert(network_http_decode((const uint8_t *)close,sizeof(close)-1,0,&off,&n)==0);
    assert(network_http_decode((const uint8_t *)close,sizeof(close)-1,1,&off,&n)==1&&n==3);
    static const char redirect[]="HTTP/1.1 302 Found\r\nLocation: https://example.com/Case\r\nContent-Length: 0\r\n\r\n";
    for(size_t i=0;i<sizeof(redirect)-1;i++)assert(network_http_decode((const uint8_t *)redirect,i,0,&off,&n)==0);
    assert(network_http_decode((const uint8_t *)redirect,sizeof(redirect)-1,0,&off,&n)==2&&n==0);
    const uint8_t *location=network_http_location((const uint8_t *)redirect,off,&n);
    assert(location&&n==24&&!memcmp(location,"https://example.com/Case",n));
    assert(!network_http_location((const uint8_t *)good,sizeof(good)-1,&n)&&!n);
    puts("PASS: HTTP split headers, bounded redirect, exact framing, truncation, duplicate location and chunk/compression rejection");
}
struct tls_refusal {unsigned started,ended;};
static int refuse_tls(void *ctx,const char *host,const struct https_io *io){
    struct tls_refusal *f=ctx;f->started++;
    assert(!strcmp(host,"https-adapter.test")&&io&&io->send&&io->recv);return 0;
}
static int forbidden_tls(void *ctx){(void)ctx;assert(0);return -1;}
static int forbidden_write(void *ctx,const uint8_t *p,size_t n){(void)p;(void)n;return forbidden_tls(ctx);}
static int forbidden_read(void *ctx,uint8_t *p,size_t n){(void)p;(void)n;return forbidden_tls(ctx);}
static void refusal_end(void *ctx){((struct tls_refusal *)ctx)->ended++;}
static void test_https_adapter(struct peer *p){
    unsigned sent=p->send_count,plain=p->tcp_data,syn=p->https_syn;
    assert(!network_https_start("https-adapter.test","/",NULL));
    assert(p->send_count==sent);
    struct tls_refusal f={0};
    const struct https_provider provider={&f,refuse_tls,forbidden_tls,forbidden_tls,forbidden_write,forbidden_read,refusal_end};
    assert(network_https_start("https-adapter.test","/",&provider));
    assert(!network_http_start("10.0.2.2","/CaseSensitive"));
    for(unsigned i=0;i<100&&network_http_poll()==NETWORK_HTTP_WAIT;i++){
        now+=100;assert(network_link_poll(NULL)==NETWORK_LINK_LEASED);
    }
    size_t n;
    assert(network_http_poll()==NETWORK_HTTP_ERROR&&!network_http_body(&n)&&!n);
    assert(f.started==1&&f.ended==1&&p->https_syn==syn+1&&p->tcp_data==plain);
    assert(network_app_status()==NETWORK_APP_IDLE);
    puts("PASS: HTTPS requires provider, routes to TCP 443, provider refusal never sends HTTP plaintext");
}
static void app_services(struct peer *p){
    uint8_t data[32];struct network_tls_bio bio;
    assert(network_app_open(NETWORK_APP_TCP,gateway,7,5000));
    for(unsigned i=0;i<30&&network_app_status()==NETWORK_APP_CONNECTING;i++){
        now+=100;assert(network_link_poll(NULL)==NETWORK_LINK_LEASED);
    }
    assert(network_app_status()==NETWORK_APP_OPEN&&network_tls_bio_init(&bio));
    assert(network_tls_bio_recv(&bio,data,sizeof(data))==-0x6900);
    assert(network_tls_bio_send(&bio,(const unsigned char *)"DATA",4)==4);
    now+=100;assert(network_link_poll(NULL)==NETWORK_LINK_LEASED);
    assert(network_tls_bio_recv(&bio,data,2)==2&&!memcmp(data,"DA",2));
    assert(network_app_read(data,sizeof(data))==2&&!memcmp(data,"TA",2));
    network_app_close();assert(network_tls_bio_send(&bio,data,1)==-0x6c00);
    assert(network_app_open(NETWORK_APP_UDP,gateway,7,5000));
    assert(!network_tls_bio_init(&bio));
    assert(network_app_send("UDP",3)==3);
    now+=100;assert(network_link_poll(NULL)==NETWORK_LINK_LEASED);
    assert(network_app_read(data,2)==-1);
    assert(network_app_read(data,sizeof(data))==3&&!memcmp(data,"UDP",3));
    network_app_close();
    assert(!network_http_start("10.0.2.2","/bad\r\n"));
    assert(network_http_start("10.0.2.2","/CaseSensitive"));
    for(unsigned i=0;i<100&&network_http_poll()==NETWORK_HTTP_WAIT;i++){
        now+=100;assert(network_link_poll(NULL)==NETWORK_LINK_LEASED);
    }
    assert(network_http_poll()==NETWORK_HTTP_OK);
    size_t len;const uint8_t *body=network_http_body(&len);
    assert(body&&len==5&&!memcmp(body,"NINJA",5));
    assert(p->http_get&&p->tcp_data>=2&&p->udp_data);
    size_t hn;const uint8_t *headers=network_http_headers(&hn);
    static const char expected_header[]="HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\n";
    assert(headers&&hn==sizeof(expected_header)-1&&!memcmp(headers,expected_header,hn));
    assert(network_http_start("10.0.2.2","/Redirect"));
    for(unsigned i=0;i<100&&network_http_poll()==NETWORK_HTTP_WAIT;i++){
        now+=100;assert(network_link_poll(NULL)==NETWORK_LINK_LEASED);
    }
    assert(network_http_poll()==NETWORK_HTTP_REDIRECT&&!network_http_body(&len)&&!len);
    headers=network_http_headers(&hn);const uint8_t *loc=network_http_location(headers,hn,&len);
    assert(loc&&len==14&&!memcmp(loc,"/CaseSensitive",len));
    assert(network_http_start("10.0.2.2","/CaseSensitive"));
    for(unsigned i=0;i<100&&network_http_poll()==NETWORK_HTTP_WAIT;i++){
        now+=100;assert(network_link_poll(NULL)==NETWORK_LINK_LEASED);
    }
    assert(network_http_poll()==NETWORK_HTTP_OK);
    assert(network_http_start("10.0.2.2","/Cancel"));
    network_http_cancel();
    assert(network_http_poll()==NETWORK_HTTP_ERROR&&!network_http_headers(&hn)&&hn==0);
    assert(!network_http_body(&len)&&len==0&&network_link_poll(NULL)==NETWORK_LINK_LEASED);
    assert(network_app_open(NETWORK_APP_UDP,gateway,7,500));
    now+=500;assert(network_app_status()==NETWORK_APP_ERROR);network_app_close();
    puts("PASS: native TCP/UDP payloads, Mbed TLS BIO semantics, actual HTTP RAM download and timeout");
}
static void test_services(struct peer *p){
    assert(!network_probe_start(NETWORK_PROBE_PING,"invalid host",0,1000));
    check_probe(NETWORK_PROBE_DNS,"ninja.test",0,1);
    check_probe(NETWORK_PROBE_PING,"10.0.2.2",0,1);
    check_probe(NETWORK_PROBE_TCP,"10.0.2.2",443,1);
    assert(p->dns&&p->ping&&p->tcp);
    p->silent=1;check_probe(NETWORK_PROBE_PING,"10.0.2.2",0,0);
    p->silent=0;
    now+=65000;assert(network_link_poll(NULL)==NETWORK_LINK_LEASED);
    check_probe(NETWORK_PROBE_PING,"10.0.2.2",0,1);
    puts("PASS: persistent DHCP, DNS response, ICMP echo, TCP SYN-ACK and probe timeout");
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
    assert(!memcmp(lease.dns,"\x0a\x00\x02\x03",4));
    test_services(&p);
    test_https_adapter(&p);
    app_services(&p);
    network_link_stop();
    assert(ip_addr_cmp(dns_getserver(0),&old_dns));
    assert(network_link_poll(&lease)==NETWORK_LINK_IDLE);
    assert(!network_probe_start(NETWORK_PROBE_PING,"10.0.2.2",0,1000));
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
extern const struct wifi_ccmp_crypto ccmp;
static const uint8_t tk[16]={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
static const uint8_t gtk[16]={16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31};
static int failed_seal(void *ctx,const uint8_t k[16],const uint8_t nonce[13],
                       const uint8_t aad[22],const uint8_t *p,size_t n,uint8_t *out,uint8_t tag[8]){
    (void)ctx;(void)k;(void)nonce;(void)aad;(void)p;
    memset(out,0xff,n);memset(tag,0xff,8);return 0;
}
static void ccmp_vectors(void){
    const uint8_t plain[]={0x08,0x41,0,0,2,0x11,0x22,0x33,0x44,0x55,
        2,1,2,3,4,5,255,255,255,255,255,255,0,0,
        0xaa,0xaa,3,0,0,0,8,6,1,2,3,4,5,6,7,8};
    /* Cross-checked with a separate Python cryptography AESCCM invocation,
     * explicit nonce 00020102030405010203040506 and raw 22-byte AAD. */
    const uint8_t expected[]={0x08,0x41,0,0,2,0x11,0x22,0x33,0x44,0x55,
        2,1,2,3,4,5,255,255,255,255,255,255,0,0,
        6,5,0,0x20,4,3,2,1,0xc9,0x44,0xc8,0x59,0x22,0x53,0x5e,0x8a,
        0x37,0x80,0xa9,0x1c,0x13,0xe9,0x5f,0xd6,0xde,0xb5,0x5e,0xa3,0x8e,0xad,0xff,0xd9};
    uint8_t wire[sizeof(expected)],out[sizeof(plain)];
    uint64_t tx=UINT64_C(0x010203040505),rx=0;
    assert(wifi_ccmp_seal(&ccmp,tk,0,&tx,plain,sizeof(plain),wire,sizeof(wire))==sizeof(wire));
    assert(!memcmp(wire,expected,sizeof(wire)));
    uint64_t kernel_tx=UINT64_C(0x010203040505),kernel_rx=0;
    uint8_t kernel_wire[sizeof(wire)];
    assert(wifi_ccmp_seal(&ninja_ccmp_crypto,tk,0,&kernel_tx,plain,sizeof(plain),kernel_wire,sizeof(kernel_wire))==sizeof(wire));
    assert(!memcmp(kernel_wire,wire,sizeof(wire)));
    assert(wifi_ccmp_open(&ninja_ccmp_crypto,tk,0,&kernel_rx,wire,sizeof(wire),out,sizeof(out))==sizeof(out)&&!memcmp(out,plain,sizeof(out)));
    kernel_rx=0;kernel_wire[sizeof(kernel_wire)-1]^=1;
    assert(!wifi_ccmp_open(&ninja_ccmp_crypto,tk,0,&kernel_rx,kernel_wire,sizeof(kernel_wire),out,sizeof(out))&&!kernel_rx);
    assert(wifi_ccmp_open(&ccmp,tk,0,&rx,wire,sizeof(wire),out,sizeof(out))==sizeof(out));
    assert(rx==tx&&!memcmp(out,plain,sizeof(out)));
    assert(!wifi_ccmp_open(&ccmp,tk,0,&rx,wire,sizeof(wire),out,sizeof(out)));
    const unsigned offsets[]={4,10,16,24,25,28,29,30,31,32,47,55};
    for(unsigned i=0;i<sizeof(offsets)/sizeof(*offsets);i++){
        rx=0;wire[offsets[i]]^=1;
        assert(!wifi_ccmp_open(&ccmp,tk,0,&rx,wire,sizeof(wire),out,sizeof(out))&&!rx);
        assert(!memcmp(out,(uint8_t[sizeof(out)]){0},sizeof(out)));
        wire[offsets[i]]^=1;
    }
    rx=0;assert(!wifi_ccmp_open(&ccmp,gtk,0,&rx,wire,sizeof(wire),out,sizeof(out))&&!rx);
    assert(!wifi_ccmp_open(&ccmp,tk,1,&rx,wire,sizeof(wire),out,sizeof(out)));
    wire[26]=1;assert(!wifi_ccmp_open(&ccmp,tk,0,&rx,wire,sizeof(wire),out,sizeof(out)));wire[26]=0;
    wire[27]=0;assert(!wifi_ccmp_open(&ccmp,tk,0,&rx,wire,sizeof(wire),out,sizeof(out)));wire[27]=0x20;
    assert(!wifi_ccmp_open(&ccmp,tk,0,&rx,wire,sizeof(wire),out,sizeof(out)-1));
    /* Retry bit and sequence number may legally change without new tag. */
    wire[1]|=8;wire[22]=0x10;wire[23]=3;
    assert(wifi_ccmp_open(&ccmp,tk,0,&rx,wire,sizeof(wire),out,sizeof(out))==sizeof(out));
    struct wifi_ccmp_crypto failed=ccmp;failed.seal=failed_seal;
    tx=0;assert(!wifi_ccmp_seal(&failed,tk,0,&tx,plain,sizeof(plain),wire,sizeof(wire))&&tx==1);
    assert(!memcmp(wire,(uint8_t[sizeof(wire)]){0},sizeof(wire)));
    tx=WIFI_CCMP_PN_MAX-1;
    assert(wifi_ccmp_seal(&ccmp,tk,0,&tx,plain,sizeof(plain),wire,sizeof(wire))==sizeof(wire));
    assert(tx==WIFI_CCMP_PN_MAX&&!wifi_ccmp_seal(&ccmp,tk,0,&tx,plain,sizeof(plain),wire,sizeof(wire)));
    /* Group key ID 2, maximum unfragmented payload, FromDS header. */
    uint8_t large[WIFI_NET_MPDU_MAX]={0},large_wire[WIFI_CCMP_MAX],large_out[WIFI_NET_MPDU_MAX];
    memcpy(large,plain,sizeof(plain));large[1]=0x42;
    memset(large+4,255,6);
    for(unsigned i=sizeof(plain);i<sizeof(large);i++)large[i]=(uint8_t)i;
    tx=0;rx=0;
    assert(wifi_ccmp_seal(&ccmp,gtk,2,&tx,large,sizeof(large),large_wire,sizeof(large_wire))==sizeof(large_wire));
    assert(large_wire[27]==0xa0);
    assert(!wifi_ccmp_open(&ccmp,gtk,0,&rx,large_wire,sizeof(large_wire),large_out,sizeof(large_out))&&!rx);
    assert(wifi_ccmp_open(&ccmp,gtk,2,&rx,large_wire,sizeof(large_wire),large_out,sizeof(large_out))==sizeof(large_out));
    assert(rx==1&&!memcmp(large_out,large,sizeof(large)));
    large[1]|=4; /* fragmented */
    assert(!wifi_ccmp_seal(&ccmp,gtk,2,&tx,large,sizeof(large),large_wire,sizeof(large_wire))&&tx==1);
    large[1]=0x42;large[0]=0x88; /* QoS unsupported */
    assert(!wifi_ccmp_seal(&ccmp,gtk,2,&tx,large,sizeof(large),large_wire,sizeof(large_wire))&&tx==1);
    puts("PASS: CCMP-128 reference vector, tampering, MIC, replay, exhausted PN and failed-encryption PN consumption");
}
/* RAM-only AP model with a synthetic controlled port. For the protected
 * data fixture, both directions really encrypt and authenticate AES-CCM. */
struct wifi_peer {
    struct peer peer;
    uint64_t generation;
    unsigned authorized,tx_calls,rx_calls,drop,revoked_on_rx,revoked_on_tx;
    unsigned secure,protected_tx,protected_rx;
    uint64_t sta_tx,ap_rx,ap_tx,sta_rx,group_tx,group_rx;
    const uint8_t *pair_key,*group_key;
};
static const uint8_t bssid[]={2,0x11,0x22,0x33,0x44,0x55};
static int wifi_authorized(void *ctx,const struct wifi_net_identity *id){
    struct wifi_peer *p=ctx;
    return p->authorized&&p->generation==id->generation&&
        !memcmp(id->station,client_mac,6)&&!memcmp(id->bssid,bssid,6);
}
static int wifi_peer_tx(void *ctx,const struct wifi_net_identity *id,const uint8_t *mpdu,size_t n){
    struct wifi_peer *p=ctx;
    assert(wifi_authorized(ctx,id));p->tx_calls++;
    assert(n>=32&&n<=WIFI_NET_MPDU_MAX&&mpdu[0]==8&&mpdu[1]==0x41);
    assert(!memcmp(mpdu+4,bssid,6)&&!memcmp(mpdu+10,client_mac,6));
    assert(!memcmp(mpdu+24,"\xaa\xaa\x03\x00\x00\x00",6));
    uint8_t verified[WIFI_NET_MPDU_MAX],wire[WIFI_CCMP_MAX];
    if(p->secure){
        size_t wn=wifi_ccmp_seal(&ccmp,tk,0,&p->sta_tx,mpdu,n,wire,sizeof(wire));
        assert(wn==n+16&&memcmp(wire+32,mpdu+24,n-24));
        assert(wifi_ccmp_open(&ccmp,tk,0,&p->ap_rx,wire,wn,verified,sizeof(verified))==n);
        mpdu=verified;p->protected_tx++;
    }
    uint8_t eth[WIFI_NET_ETH_MAX];memcpy(eth,mpdu+16,6);memcpy(eth+6,mpdu+10,6);
    memcpy(eth+12,mpdu+30,n-30);
    int result=peer_send(&p->peer,eth,n-18);
    if(p->revoked_on_tx)p->authorized=0;
    return result;
}
static int wifi_peer_rx(void *ctx,const struct wifi_net_identity *id,uint8_t *mpdu,size_t cap){
    struct wifi_peer *p=ctx;assert(wifi_authorized(ctx,id));p->rx_calls++;
    if(p->drop){p->drop--;memset(mpdu,0,32);return 32;}
    if(p->revoked_on_rx){p->authorized=0;return 0;}
    uint8_t eth[WIFI_NET_ETH_MAX];int n=peer_recv(&p->peer,eth,sizeof(eth));
    if(n<=0)return n;
    if(n<14||(size_t)n>sizeof(eth)||(size_t)n+18>cap)return -1;
    memset(mpdu,0,24);mpdu[0]=8;mpdu[1]=0x42;
    memcpy(mpdu+4,eth,6);memcpy(mpdu+10,bssid,6);memcpy(mpdu+16,eth+6,6);
    memcpy(mpdu+24,"\xaa\xaa\x03\x00\x00\x00",6);memcpy(mpdu+30,eth+12,(size_t)n-12);
    if(p->secure){
        uint8_t wire[WIFI_CCMP_MAX];
        int group=!!(mpdu[4]&1u);const uint8_t *key=group?gtk:tk;unsigned kid=group?2:0;
        uint64_t *tx=group?&p->group_tx:&p->ap_tx,*rx=group?&p->group_rx:&p->sta_rx;
        size_t wn=wifi_ccmp_seal(&ccmp,key,kid,tx,mpdu,(size_t)n+18,wire,sizeof(wire));
        assert(wn==(size_t)n+34);
        memset(mpdu,0,cap);
        assert(wifi_ccmp_open(&ccmp,key,kid,rx,wire,wn,mpdu,cap)==(size_t)n+18);
        p->protected_rx++;
    }
    return n+18;
}
static struct wifi_net_transport wifi_fixture(struct wifi_peer *p){
    struct wifi_net_transport t={.context=p,.authorized=wifi_authorized,
        .send_protected=wifi_peer_tx,.recv_verified=wifi_peer_rx};
    memcpy(t.identity.station,client_mac,6);memcpy(t.identity.bssid,bssid,6);
    t.identity.generation=p->generation;return t;
}
static void wifi_framing(void){
    struct wifi_peer p={.generation=1,.authorized=1};struct wifi_net_transport t=wifi_fixture(&p);
    uint8_t eth[WIFI_NET_ETH_MAX]={0},mpdu[WIFI_NET_MPDU_MAX],out[WIFI_NET_ETH_MAX];
    memset(eth,255,6);memcpy(eth+6,client_mac,6);eth[12]=8;eth[13]=6;
    const struct wifi_net_identity *id=&t.identity;
    for(unsigned n=14;n<=sizeof(eth);n++){
        assert(wifi_net_pack(id,eth,n,mpdu,sizeof(mpdu))==n+18);
        assert(!wifi_net_pack(id,eth,n,mpdu,n+17));
        mpdu[1]=0x42;memcpy(mpdu+4,eth,6);memcpy(mpdu+10,bssid,6);memcpy(mpdu+16,server_mac,6);
        assert(wifi_net_unpack(id,mpdu,n+18,out,sizeof(out))==n);
        assert(!memcmp(out,eth,6)&&!memcmp(out+6,server_mac,6)&&!memcmp(out+12,eth+12,n-12));
        assert(!wifi_net_unpack(id,mpdu,n+18,out,n-1));
    }
    assert(!wifi_net_pack(id,eth,13,mpdu,sizeof(mpdu)));
    assert(!wifi_net_pack(id,eth,sizeof(eth)+1,mpdu,sizeof(mpdu)));
    assert(!wifi_net_unpack(id,mpdu,sizeof(mpdu)+1,out,sizeof(out)));
    assert(wifi_net_pack(id,eth,42,mpdu,sizeof(mpdu))==60);
    mpdu[1]=0x42;memcpy(mpdu+4,client_mac,6);memcpy(mpdu+10,bssid,6);memcpy(mpdu+16,server_mac,6);
    assert(wifi_net_unpack(id,mpdu,60,out,sizeof(out))==42);
    for(unsigned n=0;n<32;n++)assert(!wifi_net_unpack(id,mpdu,n,out,sizeof(out)));
    const unsigned offsets[]={0,1,4,10,16,22,24,25,26,27,28,29,30,31};
    for(unsigned i=0;i<sizeof(offsets)/sizeof(*offsets);i++){
        unsigned at=offsets[i];mpdu[at]^=1;
        /* Receiver address toggled to multicast is valid; force unrelated unicast. */
        if(at==4)mpdu[at]=4;
        assert(!wifi_net_unpack(id,mpdu,60,out,sizeof(out)));
        if(at==4)mpdu[at]=client_mac[0];else mpdu[at]^=1;
    }
    /* No open/unencrypted, QoS, EAPOL, VLAN, fragments or four-address data. */
    mpdu[1]=2;assert(!wifi_net_unpack(id,mpdu,60,out,sizeof(out)));mpdu[1]=0x42;
    mpdu[0]=0x88;assert(!wifi_net_unpack(id,mpdu,60,out,sizeof(out)));mpdu[0]=8;
    eth[12]=0x88;eth[13]=0x8e;assert(!wifi_net_pack(id,eth,42,mpdu,sizeof(mpdu)));
    eth[12]=0x81;eth[13]=0;assert(!wifi_net_pack(id,eth,42,mpdu,sizeof(mpdu)));
    puts("PASS: restricted three-address WLAN data, LLC/SNAP, MTU and frame rejection");
}
static void wifi_transport(void){
    struct wifi_net w={0};struct network_lease lease;
    struct wifi_peer p={.generation=1};struct wifi_net_transport t=wifi_fixture(&p);
    assert(!wifi_net_start(&w,&t,15000)&&!p.tx_calls&&!p.rx_calls);
    p.authorized=1;
    /* A live Ethernet session must not be replaced or stopped by Wi-Fi. */
    struct peer eth={.silent=1};struct network_link link=make_link(&eth);
    assert(network_link_start(&link,15000)&&network_link_owned_by(&eth));
    assert(!wifi_net_start(&w,&t,15000)&&!p.tx_calls);
    wifi_net_stop(&w);assert(network_link_owned_by(&eth));
    network_link_stop();
    /* DHCP packets cross actual lwIP -> Ethernet -> 802.11 framing -> AP
     * fixture -> verified-frame callback -> Ethernet -> actual lwIP. */
    p.secure=1;p.drop=9;assert(wifi_net_start(&w,&t,15000));
    assert(!wifi_net_start(&w,&t,15000)&&network_link_owned_by(&w));
    for(unsigned i=0;i<140;i++){
        now+=100;if(wifi_net_poll(&w,&lease)==NETWORK_LINK_LEASED)break;
    }
    assert(wifi_net_poll(&w,&lease)==NETWORK_LINK_LEASED);
    assert(!memcmp(lease.address,address,4)&&!memcmp(lease.mask,mask,4)&&!memcmp(lease.gateway,gateway,4));
    assert(!memcmp(lease.dns,"\x0a\x00\x02\x03",4));
    assert(p.peer.discover&&p.peer.request&&p.peer.arp&&w.dropped==9&&w.tx&&w.rx);
    /* Unique name forces DNS traffic instead of accepting prior cache. */
    check_probe(NETWORK_PROBE_DNS,"wireless-fixture.test",0,1);
    check_probe(NETWORK_PROBE_PING,"10.0.2.2",0,1);
    check_probe(NETWORK_PROBE_TCP,"10.0.2.2",443,1);
    assert(p.peer.dns&&p.peer.ping&&p.peer.tcp);
    app_services(&p.peer);assert(p.peer.http_get&&p.peer.udp_data);
    assert(p.protected_tx&&p.protected_rx&&p.sta_tx==p.ap_rx&&p.ap_tx==p.sta_rx&&p.group_tx==p.group_rx);
    unsigned sent=p.tx_calls,received=p.rx_calls;
    p.generation++; /* key/association replacement invalidates session */
    assert(wifi_net_poll(&w,&lease)==NETWORK_LINK_FAILED&&!w.active);
    assert(!memcmp(&lease,&(struct network_lease){0},sizeof(lease)));
    assert(p.tx_calls==sent&&p.rx_calls==received&&!network_link_owned_by(&w));
    assert(!network_probe_start(NETWORK_PROBE_PING,"10.0.2.2",0,1000));
    assert(!wifi_net_start(&w,&t,1000));t=wifi_fixture(&p);
    p.peer.silent=1;assert(wifi_net_start(&w,&t,500));
    now+=500;assert(wifi_net_poll(&w,&lease)==NETWORK_LINK_FAILED&&!w.active);
    assert(!memcmp(&lease,&(struct network_lease){0},sizeof(lease)));
    p.revoked_on_tx=1;p.authorized=1;assert(!wifi_net_start(&w,&t,1000)&&!w.active);
    p.revoked_on_tx=0;p.authorized=1;p.revoked_on_rx=1;
    assert(wifi_net_start(&w,&t,1000));
    assert(wifi_net_poll(&w,&lease)==NETWORK_LINK_FAILED&&!w.active);
    p.revoked_on_rx=0;p.authorized=1;assert(wifi_net_start(&w,&t,1000));
    wifi_net_stop(&w);assert(wifi_net_poll(&w,&lease)==NETWORK_LINK_IDLE&&!w.active);
    /* Generic link stop and subsequent Ethernet ownership do not let a
     * stale WLAN object tear down the replacement. */
    assert(wifi_net_start(&w,&t,1000));network_link_stop();
    assert(network_link_start(&link,1000));assert(wifi_net_poll(&w,&lease)==NETWORK_LINK_FAILED);
    assert(network_link_owned_by(&eth));wifi_net_stop(&w);assert(network_link_owned_by(&eth));
    network_link_stop();
    puts("PASS: real lwIP DHCP/DNS/ICMP/TCP/UDP/HTTP over AES-CCMP protected RAM WLAN; port, generation, timeout, revocation and Ethernet isolation");
}
/* Full driver-facing bridge test. The DMA completion and RF are simulated;
 * actual descriptor validation, CCMP and lwIP are not stubbed. */
static int radio_guard(void *ctx,const struct wifi_net_identity *id,unsigned ch){
    return ch==6&&wifi_authorized(ctx,id);
}
static int radio_tx(void *ctx,const struct wifi_net_identity *id,const uint8_t *wire,size_t n){
    struct wifi_peer *p=ctx;assert(radio_guard(ctx,id,6));
    struct ar9287_tx_plan plan={.desc_phys=0x100000,.buf_phys=0x101000,.channel=6,.chain=1,.power=20,.airtime=100,
        .sequence=(uint16_t)((wire[22]>>4)|(wire[23]<<4))};
    memcpy(plan.station,id->station,6);memcpy(plan.bssid,id->bssid,6);
    struct ar9287_tx_desc d;
    assert(ar9287_tx_prepare_protected(&plan,&d,wire,(unsigned)n)&&d.ctl[1]==n);
    uint8_t plain[WIFI_NET_MPDU_MAX];
    size_t len=wifi_ccmp_open(&ccmp,p->pair_key?p->pair_key:tk,0,&p->ap_rx,wire,n,plain,sizeof(plain));
    assert(len==n-16);p->protected_tx++;
    return wifi_peer_tx(ctx,id,plain,len)==0;
}
static unsigned append_fcs(uint8_t *buf,unsigned n){
    uint32_t c=~0u;
    for(unsigned i=0;i<n;i++){c^=buf[i];for(unsigned j=0;j<8;j++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}
    c=~c;for(unsigned j=0;j<4;j++)buf[n+j]=(uint8_t)(c>>(8*j));return n+4;
}
static int radio_rx(void *ctx,const struct wifi_net_identity *id,uint8_t *wire,size_t cap){
    struct wifi_peer *p=ctx;assert(radio_guard(ctx,id,6));
    uint8_t plain[WIFI_NET_MPDU_MAX],dma[AR9287_RX_BYTES];
    int n=wifi_peer_rx(ctx,id,plain,sizeof(plain));
    if(n<=0)return n;
    int group=!!(plain[4]&1u);
    size_t len=wifi_ccmp_seal(&ccmp,group?(p->group_key?p->group_key:gtk):(p->pair_key?p->pair_key:tk),group?2:0,
        group?&p->group_tx:&p->ap_tx,plain,(size_t)n,dma,sizeof(dma)-4);
    assert(len==(size_t)n+16);
    struct ar9287_rx_burst burst;struct ar9287_rx_desc desc;
    const uint64_t addr=0x201000;const uint8_t *buf=dma;
    assert(ar9287_rx_prepare(&burst,&desc,0x200000,&addr,1));
    desc.status[1]=append_fcs(dma,(unsigned)len);desc.status[8]=3;
    struct ar9287_rx_trace trace={.phase=AR_RX_DONE,.isolated=1,.stopped=1};
    assert(ar9287_rx_copy_protected(&burst,&desc,&buf,&trace,0,id->station,id->bssid,wire,(unsigned)cap)==(int)len);
    trace.quarantine=1;assert(ar9287_rx_copy_protected(&burst,&desc,&buf,&trace,0,id->station,id->bssid,wire,(unsigned)cap)==-1);
    trace.quarantine=0;dma[len]^=1;
    assert(!ar9287_rx_copy_protected(&burst,&desc,&buf,&trace,0,id->station,id->bssid,wire,(unsigned)cap));
    p->protected_rx++;return (int)len;
}
static int radio_revoke(void *ctx,uint64_t gen){
    struct wifi_peer *p=ctx;assert(gen==p->generation);p->authorized=0;p->revoked_on_rx++;return 1;
}
static void driver_bridge(void){
    struct wifi_peer p={.generation=10,.authorized=1};
    struct ar9287_link a={0};struct network_lease lease;
    struct wpa2_join join={.phase=WPA2_JOIN_ACCEPTED,.generation=10,.aid=1,.peer={.channel=6}};
    memcpy(join.peer.ap,bssid,6);memcpy(join.peer.station,client_mac,6);
    struct wpa2_keys keys={.phase=WPA2_KEYS_CLOSED,.generation=10};
    struct ar9287_link_keybank bank={.generation=10,.gtk_index=2};
    memcpy(bank.tk,tk,16);memcpy(bank.gtk,gtk,16);
    const struct ar9287_link_io io={&p,radio_guard,radio_tx,radio_rx,radio_revoke};
    assert(!ar9287_link_start(&a,&join,&keys,&bank,&ninja_ccmp_crypto,&io,15000)&&!p.tx_calls);
    keys.phase=WPA2_KEYS_READY;
    assert(ar9287_link_start(&a,&join,&keys,&bank,&ninja_ccmp_crypto,&io,15000));
    for(unsigned i=0;i<140;i++){
        now+=100;if(ar9287_link_poll(&a,&lease)==NETWORK_LINK_LEASED)break;
    }
    assert(ar9287_link_poll(&a,&lease)==NETWORK_LINK_LEASED&&!memcmp(lease.address,address,4));
    assert(p.peer.discover&&p.peer.request&&p.protected_tx&&p.protected_rx);
    check_probe(NETWORK_PROBE_DNS,"ar9287-bridge.test",0,1);
    check_probe(NETWORK_PROBE_PING,"10.0.2.2",0,1);
    check_probe(NETWORK_PROBE_TCP,"10.0.2.2",443,1);
    app_services(&p.peer);
    assert(bank.tx_pn==p.ap_rx&&bank.pairwise_rx==p.ap_tx&&bank.group_rx==p.group_tx);
    keys.phase=WPA2_KEYS_CLOSED;
    assert(ar9287_link_poll(&a,&lease)==NETWORK_LINK_FAILED&&!a.active&&!network_link_owned_by(&a.net));
    assert(p.revoked_on_rx==1&&!p.authorized);
    keys.phase=WPA2_KEYS_READY;
    assert(!ar9287_link_start(&a,&join,&keys,&bank,&ninja_ccmp_crypto,&io,1000)); /* no replayed session */
    puts("PASS: AR9287 descriptor/CCMP/lwIP bridge DHCP, DNS, ping, TCP, UDP, HTTP and key revocation (RAM radio only)");
}
/* Full software station lifecycle against a RAM AP. Real wrapped M3,
 * actual CCMP and lwIP; no manually marked WPA2 state or injected keys
 * on the station side. AP derives reference fixture session separately. */
struct station_peer {
    struct wifi_peer radio;
    struct wpa2_join_peer id;
    unsigned mgmt,messages,aborts,nonces,fail_m4,fail_revoke;
    uint8_t snonce[32],m1[99],m2[WPA2_M2_BYTES],m3[155],ptk[48];
};
static const uint8_t station_rsn[]={1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2};
static int sp_guard(void *ctx,uint64_t g,const struct wpa2_join_peer *id){
    struct station_peer *p=ctx;
    return !p->radio.authorized&&g==p->radio.generation&&!memcmp(id,&p->id,sizeof(*id));
}
static int sp_send(void *ctx,uint64_t g,const uint8_t *f,unsigned n){
    struct station_peer *p=ctx;assert(sp_guard(p,g,&p->id)&&p->mgmt<2);
    assert(n>=30&&f[0]==(p->mgmt?0:0xb0)&&!memcmp(f+4,bssid,6)&&!memcmp(f+10,client_mac,6));
    p->mgmt++;return 1;
}
static void sp_header(uint8_t *f,unsigned type){
    memset(f,0,192);f[0]=(uint8_t)type;memcpy(f+4,client_mac,6);
    memcpy(f+10,bssid,6);memcpy(f+16,bssid,6);
}
static int sp_recv(void *ctx,uint64_t g,uint8_t *f,unsigned cap){
    struct station_peer *p=ctx;assert(sp_guard(p,g,&p->id)&&cap>=192);
    sp_header(f,p->mgmt==1?0xb0:0x10);
    if(p->mgmt==1){f[26]=2;return (int)append_fcs(f,30);}
    f[24]=0x11;f[28]=7;f[29]=0xc0;f[30]=1;f[31]=4;
    memcpy(f+32,(uint8_t[]){0x82,0x84,0x8c,24},4);return (int)append_fcs(f,36);
}
static int sp_wait(void *ctx){(void)ctx;return 1;}
static int sp_abort(void *ctx,uint64_t g){
    struct station_peer *p=ctx;assert(g==p->radio.generation&&!p->radio.authorized);
    p->aborts++;return 1;
}
static int sp_nonce(void *ctx,uint64_t g,uint8_t n[32]){
    struct station_peer *p=ctx;assert(sp_guard(p,g,&p->id)&&!p->mgmt);
    memcpy(n,p->snonce,32);p->nonces++;return 1;
}
static int sp_eapol(void *ctx,uint64_t g,uint8_t *f,unsigned cap){
    struct station_peer *p=ctx;assert(sp_guard(p,g,&p->id)&&p->mgmt==2&&cap>=192);
    sp_header(f,8);f[1]=2;memcpy(f+24,(uint8_t[]){0xaa,0xaa,3,0,0,0,0x88,0x8e},8);
    unsigned n=p->messages?sizeof(p->m3):sizeof(p->m1);
    memcpy(f+32,p->messages?p->m3:p->m1,n);return (int)append_fcs(f,n+32);
}
static int sp_m2(void *ctx,uint64_t g,const uint8_t *f,unsigned n){
    struct station_peer *p=ctx;assert(sp_guard(p,g,&p->id)&&!p->messages&&n==sizeof(p->m2)&&!memcmp(f,p->m2,n));
    p->messages++;return 1;
}
static int sp_m4(void *ctx,uint64_t g,const uint8_t *f,unsigned n){
    struct station_peer *p=ctx;assert(sp_guard(p,g,&p->id)&&p->messages==1&&n==99&&f[16]==2);
    uint8_t b[99],digest[20];
    memcpy(b,f,n);memset(b+81,0,16);
    assert(wifi_test_hmac(p->ptk,b,n,digest)&&!memcmp(f+81,digest,16));
    p->messages++;return !p->fail_m4;
}
static int sp_open(void *ctx,uint64_t g){
    struct station_peer *p=ctx;assert(sp_guard(p,g,&p->id)&&p->messages==2);
    p->radio.authorized=1;return 1;
}
static int sp_revoke(void *ctx,uint64_t g){
    struct wifi_peer *radio=ctx;struct station_peer *p=(struct station_peer *)radio;
    assert(radio_revoke(radio,g));return !p->fail_revoke;
}
static unsigned sp_beacon(uint8_t *f){
    sp_header(f,0x80);memset(f+4,255,6);f[34]=0x11;unsigned n=36;
    memcpy(f+n,(uint8_t[]){0,4,'I','E','E','E',1,4,0x82,0x84,0x8c,24,3,1,6,48,18},17);n+=17;
    memcpy(f+n,station_rsn,18);return append_fcs(f,n+18);
}
static void sp_prepare(struct station_peer *p,uint64_t g,unsigned nonce_variant,uint64_t group_floor,const uint8_t *trusted_nonce){
    memset(p,0,sizeof(*p));p->id.channel=6;p->id.ssid_len=4;memcpy(p->id.ssid,"IEEE",4);
    memcpy(p->id.ap,bssid,6);memcpy(p->id.station,client_mac,6);
    p->radio.generation=g;p->radio.group_tx=group_floor;
    p->radio.pair_key=p->ptk+32;p->radio.group_key=gtk;
    p->m1[0]=2;p->m1[1]=3;p->m1[3]=95;p->m1[4]=2;p->m1[6]=0x8a;p->m1[8]=16;p->m1[16]=1;
    for(unsigned i=0;i<32;i++){p->m1[17+i]=(uint8_t)(i+1);p->snonce[i]=(uint8_t)(i+33+nonce_variant);}
    if(trusted_nonce)memcpy(p->snonce,trusted_nonce,32);
    struct wpa2_session s={0};
    assert(wpa2_begin(&s,&ninja_wpa2_crypto,station_rsn,18,p->id.ssid,4,
        (const uint8_t *)"password",8,bssid,client_mac,p->snonce));
    assert(wpa2_m1(&s,&ninja_wpa2_crypto,bssid,client_mac,p->m1,99,p->m2));memcpy(p->ptk,s.ptk,48);wpa2_clear(&s);
    uint8_t data[48]={48,18};memcpy(data+2,station_rsn,18);
    memcpy(data+20,(uint8_t[]){221,22,0,15,172,1,2,0},8);memcpy(data+28,gtk,16);data[44]=221;
    memcpy(p->m3,p->m1,99);p->m3[3]=151;p->m3[5]=0x13;p->m3[6]=0xca;p->m3[16]=2;p->m3[98]=56;
    assert(wifi_test_wrap(p->ptk+16,data,sizeof(data),p->m3+99));
    uint8_t digest[20];
    assert(wifi_test_hmac(p->ptk,p->m3,sizeof(p->m3),digest));memcpy(p->m3+81,digest,16);
}
static void station_lifecycle(void){
    struct ar9287_station s={0};struct station_peer p;
    const struct ar9287_station_io io={
        .join={&p,sp_guard,sp_send,sp_recv,sp_wait,sp_abort},
        .eapol={&p,sp_guard,sp_nonce,sp_eapol,sp_m2,sp_wait},
        .data={&p.radio,radio_guard,radio_tx,radio_rx,sp_revoke},
        .ctx=&p,.send_m4=sp_m4,.open_port=sp_open};
    uint8_t beacon[192];unsigned n=sp_beacon(beacon);uint64_t floor=0;
    /* Never even start association while Ethernet owns lwIP. */
    struct peer eth={0};struct network_link wired=make_link(&eth);
    assert(network_link_start(&wired,1000)&&!network_link_available());
    sp_prepare(&p,1,1,0,0);
    assert(!ar9287_station_start_fixture(&s,&io,1,&p.id,beacon,n,2,(const uint8_t *)"password",8,15000));
    assert(!p.nonces&&!p.mgmt&&network_link_owned_by(&eth));
    network_link_stop();assert(network_link_available());
    for(unsigned g=1;g<=2;g++){
        sp_prepare(&p,g,g,floor,0);
        assert(ar9287_station_start_fixture(&s,&io,g,&p.id,beacon,n,2,(const uint8_t *)"password",8,15000));
        assert(s.bank.group_rx==floor&&s.bank.tx_pn<=1);
        struct network_lease lease;
        for(unsigned i=0;i<140;i++){now+=100;if(ar9287_station_poll(&s,&lease)==NETWORK_LINK_LEASED)break;}
        assert(ar9287_station_poll(&s,&lease)==NETWORK_LINK_LEASED&&!memcmp(lease.address,address,4));
        assert(p.messages==2&&p.radio.protected_tx&&p.radio.protected_rx&&s.bank.group_rx>=floor);
        check_probe(NETWORK_PROBE_DNS,"station.test",0,1);
        check_probe(NETWORK_PROBE_PING,"10.0.2.2",0,1);
        floor=s.bank.group_rx;assert(floor>0);
        assert(ar9287_station_stop(&s)&&!p.radio.authorized&&p.aborts==1&&p.radio.revoked_on_rx==1);
        assert(!memcmp(&s.bank,&(struct ar9287_link_keybank){0},sizeof(s.bank))&&s.used==g+1);
        assert(s.history[s.group_slot].floor==floor);
    }
    /* Reject old TK even with a fresh generation. No M4 or DHCP. */
    sp_prepare(&p,3,1,floor,0);
    assert(!ar9287_station_start_fixture(&s,&io,3,&p.id,beacon,n,2,(const uint8_t *)"password",8,15000));
    assert(p.messages==1&&!p.radio.authorized&&!p.radio.tx_calls&&p.aborts==1&&s.used==3);
    sp_prepare(&p,4,4,floor,0);p.fail_m4=1;p.fail_revoke=1;
    assert(!ar9287_station_start_fixture(&s,&io,4,&p.id,beacon,n,2,(const uint8_t *)"password",8,15000));
    assert(s.quarantine&&!p.radio.authorized&&!p.radio.tx_calls&&p.aborts==1);
    assert(!memcmp(&s.bank,&(struct ar9287_link_keybank){0},sizeof(s.bank)));
    assert(!ar9287_station_start_fixture(&s,&io,5,&p.id,beacon,n,2,(const uint8_t *)"password",8,15000));
    /* Exercise the production entry point with the known first
     * HMAC_DRBG output for a public 01..30 seed; radio nonce must not run. */
    struct ar9287_station secure={0};
    char seed[97];for(unsigned i=0;i<48;i++)snprintf(seed+i*2,3,"%02x",i+1);
    const uint8_t expected[32]={0xc7,0xff,0x15,0xb9,0x68,0x9a,0x1d,0x12,
        0x67,0x67,0x4b,0xd4,0x11,0x27,0xf3,0xa6,0xa8,0x8c,0x1e,0xd1,0x58,0xee,0xda,0x21,
        0x6e,0x3c,0xce,0x84,0xce,0x45,0x5e,0xdb};
    assert(ninja_entropy_seed_hex(seed,96));
    sp_prepare(&p,1,0,0,expected);
    assert(ar9287_station_start(&secure,&io,1,&p.id,beacon,n,2,(const uint8_t *)"password",8,15000));
    assert(!p.nonces&&p.messages==2&&secure.port);
    struct network_lease secure_lease;
    for(unsigned i=0;i<140;i++){now+=100;if(ar9287_station_poll(&secure,&secure_lease)==NETWORK_LINK_LEASED)break;}
    assert(ar9287_station_poll(&secure,&secure_lease)==NETWORK_LINK_LEASED&&!memcmp(secure_lease.address,address,4));
    assert(ar9287_station_stop(&secure)&&!secure.eapol_io.nonce);
    ninja_entropy_forget();
    puts("PASS: production station kernel-CSPRNG nonce, WPA2 and protected DHCP; injected radio nonce ignored");
    puts("PASS: complete simulated WPA2-to-CCMP-to-lwIP DHCP/DNS/ping, GTK floor across reconnect, TK reuse refusal and quarantine");
}
static void autostart_policy(void){
    unsigned claimed=0;
    assert(!network_autostart_claim(&claimed,0,0)&&!claimed);
    assert(!network_autostart_claim(&claimed,1,1)&&!claimed);
    assert(network_autostart_claim(&claimed,0,1)&&claimed);
    /* Failure, closure and a subsequent desktop entry cannot retry. */
    assert(!network_autostart_claim(&claimed,0,1));
    claimed=1; /* manual BCMNET, NETDOWN, or WIFIROM */
    assert(!network_autostart_claim(&claimed,0,1));
    assert(!network_autostart_claim(NULL,0,1));
    puts("PASS: network automatic start once per boot, absent/active gate, manual start and explicit disconnect latch");
}
int main(void){
    autostart_policy();
    http_parser();
    https_tests();
    unsigned expected=NET_TEST_ARP|NET_TEST_ICMP|NET_TEST_BAD_CHECKSUM|NET_TEST_UDP|NET_TEST_DHCP;
    for(unsigned i=0;i<5;i++){
        unsigned result=network_selftest();
        printf("Network protocol result: 0x%02x\n",result);
        assert(result==expected);
    }
    test_bcm_link();
    ccmp_vectors();
    wifi_framing();
    wifi_transport();
    driver_bridge();
    station_lifecycle();
    test_link();
    assert(network_selftest()==expected);
    puts("PASS: ReactOS-bundled lwIP real ARP, ICMP, bad checksum rejection, UDP and DHCP DISCOVER via isolated Ethernet");
}
