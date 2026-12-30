/* Independent restricted 802.11 infrastructure data/LLC conversion.
 * Reference: Linux ieee80211_data_to_8023_exthdr and RFC 1042 framing.
 * No radio access, DMA buffers, association or cryptographic implementation. */
#include "wifi-net.h"
static void zero(void *p,size_t n){uint8_t *d=p;while(n--)*d++=0;}
static void cp(uint8_t *d,const uint8_t *s,size_t n){while(n--)*d++=*s++;}
static int eq(const uint8_t *a,const uint8_t *b,size_t n){while(n--)if(*a++!=*b++)return 0;return 1;}
static int nonzero(const uint8_t *a){unsigned n=0;for(unsigned i=0;i<6;i++)n|=a[i];return n!=0;}
static int unicast(const uint8_t *a){return !(a[0]&1u)&&nonzero(a);}
static int identity_ok(const struct wifi_net_identity *id){
    return id&&id->generation&&unicast(id->station)&&unicast(id->bssid)&&!eq(id->station,id->bssid,6);
}
static int ether_ok(const uint8_t *p){return p[0]==8&&(p[1]==0||p[1]==6);}
static const uint8_t snap[]={0xaa,0xaa,3,0,0,0};
size_t wifi_net_pack(const struct wifi_net_identity *id,const uint8_t *eth,size_t n,uint8_t *out,size_t cap){
    if(!identity_ok(id)||!eth||!out||n<14||n>WIFI_NET_ETH_MAX||
       cap<n+18||!eq(eth+6,id->station,6)||!nonzero(eth)||!ether_ok(eth+12))return 0;
    zero(out,24);out[0]=8;out[1]=0x41; /* ToDS protected data, no QoS/fragment */
    cp(out+4,id->bssid,6);cp(out+10,id->station,6);cp(out+16,eth,6);
    cp(out+24,snap,6);cp(out+30,eth+12,n-12);return n+18;
}
size_t wifi_net_unpack(const struct wifi_net_identity *id,const uint8_t *p,size_t n,uint8_t *out,size_t cap){
    if(!identity_ok(id)||!p||!out||n<32||n>WIFI_NET_MPDU_MAX||cap<n-18||
       p[0]!=8||(p[1]&~0x28u)!=0x42u||(p[22]&15u)||
       !eq(p+10,id->bssid,6)||!nonzero(p+4)||
       (!(p[4]&1u)&&!eq(p+4,id->station,6))||!unicast(p+16)||
       !eq(p+24,snap,6)||!ether_ok(p+30))return 0;
    cp(out,p+4,6);cp(out+6,p+16,6);cp(out+12,p+30,n-30);return n-18;
}
static int ready(struct wifi_net *w){
    return w->active&&w->transport.authorized(w->transport.context,&w->transport.identity)==1;
}
static int send(void *context,const uint8_t *p,size_t n){
    struct wifi_net *w=context;
    if(!ready(w))return -1;
    size_t len=wifi_net_pack(&w->transport.identity,p,n,w->scratch,sizeof(w->scratch));
    if(!len)return -1;
    int result=w->transport.send_protected(w->transport.context,&w->transport.identity,w->scratch,len);
    zero(w->scratch,sizeof(w->scratch));
    if(result||!ready(w))return -1;
    w->tx++;return 0;
}
static int recv(void *context,uint8_t *p,size_t cap){
    struct wifi_net *w=context;
    /* Exactly bounded work even when every verified frame is unsupported. */
    for(unsigned i=0;i<8;i++){
        if(!ready(w))return -1;
        int n=w->transport.recv_verified(w->transport.context,&w->transport.identity,w->scratch,sizeof(w->scratch));
        if(!ready(w)||n<0||n>(int)sizeof(w->scratch)){zero(w->scratch,sizeof(w->scratch));return -1;}
        if(!n){zero(w->scratch,sizeof(w->scratch));return 0;}
        size_t len=wifi_net_unpack(&w->transport.identity,w->scratch,(size_t)n,p,cap);
        zero(w->scratch,sizeof(w->scratch));
        if(len){w->rx++;return (int)len;}
        w->dropped++;
    }
    return 0;
}
static void detach(struct wifi_net *w,enum network_link_state state){
    w->active=0;
    if(network_link_owned_by(w))network_link_stop();
    zero(&w->transport,sizeof(w->transport));zero(w->scratch,sizeof(w->scratch));w->state=state;
}
int wifi_net_start(struct wifi_net *w,const struct wifi_net_transport *t,uint32_t timeout){
    if(!w||w->active||!t||!identity_ok(&t->identity)||!t->authorized||!t->send_protected||
       !t->recv_verified||!timeout||timeout>60000)return 0;
    zero(w,sizeof(*w));w->transport=*t;w->active=1;
    if(!ready(w)){detach(w,NETWORK_LINK_FAILED);return 0;}
    struct network_link link={.context=w,.send=send,.recv=recv};
    cp(link.mac,t->identity.station,6);
    if(!network_link_start(&link,timeout)||!ready(w)){detach(w,NETWORK_LINK_FAILED);return 0;}
    w->state=NETWORK_LINK_WAITING;return 1;
}
enum network_link_state wifi_net_poll(struct wifi_net *w,struct network_lease *lease){
    if(lease)zero(lease,sizeof(*lease));
    if(!w)return NETWORK_LINK_FAILED;
    if(!w->active)return w->state;
    if(!network_link_owned_by(w)||!ready(w)){detach(w,NETWORK_LINK_FAILED);return w->state;}
    enum network_link_state s=network_link_poll(lease);
    if((s!=NETWORK_LINK_WAITING&&s!=NETWORK_LINK_LEASED)||!ready(w)){
        if(lease)zero(lease,sizeof(*lease));
        detach(w,NETWORK_LINK_FAILED);return w->state;
    }
    w->state=s;return s;
}
void wifi_net_stop(struct wifi_net *w){if(w){detach(w,NETWORK_LINK_IDLE);}}
