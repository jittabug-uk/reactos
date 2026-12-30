#include "ar9287-link.h"
static void cp(uint8_t *d,const uint8_t *s,size_t n){while(n--)*d++=*s++;}
static void wipe(void *p,size_t n){volatile uint8_t *d=p;while(n--)*d++=0;}
static int eq(const uint8_t *p,const uint8_t *q,size_t n){while(n--)if(*p++!=*q++)return 0;return 1;}
static int authorized(void *arg,const struct wifi_net_identity *id){
    struct ar9287_link *a=arg;
    return a->active&&!a->quarantine&&a->join&&a->keys&&a->bank&&a->io&&
        a->join->phase==WPA2_JOIN_ACCEPTED&&a->keys->phase==WPA2_KEYS_READY&&
        a->generation==id->generation&&a->join->generation==id->generation&&
        a->keys->generation==id->generation&&a->bank->generation==id->generation&&
        a->join->aid&&a->join->aid<=2007&&a->join->peer.channel>=1&&a->join->peer.channel<=13&&
        a->bank->gtk_index>=1&&a->bank->gtk_index<=3&&a->bank->sequence<4096&&
        eq(id->station,a->join->peer.station,6)&&eq(id->bssid,a->join->peer.ap,6)&&
        a->io->guard(a->io->ctx,id,a->join->peer.channel)==1;
}
static int send(void *arg,const struct wifi_net_identity *id,const uint8_t *p,size_t n){
    struct ar9287_link *a=arg;
    if(!authorized(a,id)||n<32||n>sizeof(a->plain)||p[0]!=8||p[1]!=0x41||
       !eq(p+4,id->bssid,6)||!eq(p+10,id->station,6))return -1;
    cp(a->plain,p,n);
    unsigned seq=a->bank->sequence;
    a->bank->sequence=(uint16_t)((seq+1)&4095u);
    a->plain[22]=(uint8_t)(seq<<4);a->plain[23]=(uint8_t)(seq>>4);
    size_t bytes=wifi_ccmp_seal(a->crypto,a->bank->tk,0,&a->bank->tx_pn,
                              a->plain,n,a->wire,sizeof(a->wire));
    wipe(a->plain,sizeof(a->plain));
    int ok=bytes&&authorized(a,id)&&a->io->tx(a->io->ctx,id,a->wire,bytes)==1;
    wipe(a->wire,sizeof(a->wire));
    if(!ok||!authorized(a,id)){a->quarantine=1;return -1;}
    return 0;
}
static int receive(void *arg,const struct wifi_net_identity *id,uint8_t *p,size_t cap){
    struct ar9287_link *a=arg;
    for(unsigned i=0;i<8;i++){
        if(!authorized(a,id))return -1;
        int n=a->io->rx(a->io->ctx,id,a->wire,sizeof(a->wire));
        if(!authorized(a,id)||n<0||n>(int)sizeof(a->wire)){
            wipe(a->wire,sizeof(a->wire));a->quarantine=1;return -1;
        }
        if(!n){wipe(a->wire,sizeof(a->wire));return 0;}
        size_t len=0;
        if(n>=48&&a->wire[0]==8&&(a->wire[1]&~0x28u)==0x42u&&
           eq(a->wire+10,id->bssid,6)){
            int group=!!(a->wire[4]&1u);
            if(group||eq(a->wire+4,id->station,6))
                len=wifi_ccmp_open(a->crypto,group?a->bank->gtk:a->bank->tk,
                    group?a->bank->gtk_index:0,group?&a->bank->group_rx:&a->bank->pairwise_rx,
                    a->wire,(size_t)n,a->plain,sizeof(a->plain));
        }
        wipe(a->wire,sizeof(a->wire));
        if(!authorized(a,id)){wipe(a->plain,sizeof(a->plain));return -1;}
        if(len&&len<=cap){cp(p,a->plain,len);wipe(a->plain,sizeof(a->plain));return (int)len;}
        wipe(a->plain,sizeof(a->plain));
    }
    return 0;
}
int ar9287_link_stop(struct ar9287_link *a){
    if(!a)return 0;
    if(!a->active)return !a->quarantine;
    a->active=0;wifi_net_stop(&a->net);
    int safe=a->io&&a->io->revoke(a->io->ctx,a->generation)==1;
    a->quarantine|=!safe;
    wipe(a->wire,sizeof(a->wire));wipe(a->plain,sizeof(a->plain));
    a->join=0;a->keys=0;a->bank=0;a->crypto=0;a->io=0;
    return safe&&!a->quarantine;
}
int ar9287_link_start(struct ar9287_link *a,const struct wpa2_join *join,const struct wpa2_keys *keys,
    struct ar9287_link_keybank *bank,const struct wifi_ccmp_crypto *crypto,const struct ar9287_link_io *io,uint32_t timeout){
    if(!a||a->active||a->quarantine||!join||!keys||!bank||!crypto||!crypto->seal||!crypto->open||
       !io||!io->guard||!io->tx||!io->rx||!io->revoke||!timeout||timeout>60000||
       !join->generation||join->generation<=a->generation||
       join->phase!=WPA2_JOIN_ACCEPTED||keys->phase!=WPA2_KEYS_READY||
       keys->generation!=join->generation||bank->generation!=join->generation||
       bank->tx_pn>=WIFI_CCMP_PN_MAX||bank->pairwise_rx>WIFI_CCMP_PN_MAX||bank->group_rx>WIFI_CCMP_PN_MAX)return 0;
    a->generation=join->generation;a->active=1;a->join=join;a->keys=keys;
    a->bank=bank;a->crypto=crypto;a->io=io;
    struct wifi_net_transport t={.context=a,.identity={.generation=a->generation},
        .authorized=authorized,.send_protected=send,.recv_verified=receive};
    cp(t.identity.station,join->peer.station,6);cp(t.identity.bssid,join->peer.ap,6);
    if(!authorized(a,&t.identity)||!wifi_net_start(&a->net,&t,timeout)){
        ar9287_link_stop(a);return 0;
    }
    return 1;
}
enum network_link_state ar9287_link_poll(struct ar9287_link *a,struct network_lease *lease){
    if(!a||!a->active){if(lease)wipe(lease,sizeof(*lease));return NETWORK_LINK_IDLE;}
    enum network_link_state s=wifi_net_poll(&a->net,lease);
    if(s!=NETWORK_LINK_WAITING&&s!=NETWORK_LINK_LEASED){ar9287_link_stop(a);return NETWORK_LINK_FAILED;}
    return s;
}
