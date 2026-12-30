#include "ar9287-link.h"
#include "wifi-crypto.h"
#include "entropy.h"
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


/* Keep fingerprints, not retired temporal keys. Never evict history
 * within this boot. GTK reuse is allowed only for the same AP/station
 * and carries the largest authenticated replay floor forward. */
static int fingerprint(const uint8_t key[16],uint8_t out[20]){
    static const uint8_t label[]="NinjaOS CCMP key history v1";
    return ninja_wpa2_crypto.hmac_sha1(ninja_wpa2_crypto.ctx,key,16,label,sizeof(label)-1,out);
}
static int station_key_guard(void *ctx,uint64_t g,const uint8_t *ap,const uint8_t *sta){
    struct ar9287_station *s=ctx;const struct wpa2_join *j=&s->connection.join;
    return s->io&&!s->quarantine&&!s->port&&j->phase==WPA2_JOIN_ACCEPTED&&
        j->generation==g&&s->connection.generation==g&&
        eq(ap,j->peer.ap,6)&&eq(sta,j->peer.station,6)&&
        s->io->eapol.guard(s->io->eapol.ctx,g,&j->peer)==1;
}
static int stage_keys(void *ctx,uint64_t g,const uint8_t *tk,const uint8_t *gtk,
                      unsigned idx,const uint8_t *rsc){
    struct ar9287_station *s=ctx;const struct wpa2_join_peer *p=&s->connection.join.peer;
    uint8_t a[20]={0},b[20]={0};int ok=0;
    unsigned group=AR9287_KEY_HISTORY;
    if(s->staged||s->used>AR9287_KEY_HISTORY||idx<1||idx>3||
       !station_key_guard(s,g,p->ap,p->station)||eq(tk,gtk,16)||
       !fingerprint(tk,a)||!fingerprint(gtk,b)||eq(a,b,20))goto done;
    uint64_t floor=0;for(unsigned i=0;i<6;i++)floor|=(uint64_t)rsc[i]<<(8*i);
    for(unsigned i=0;i<s->used;i++){
        struct ar9287_key_record *r=&s->history[i];
        if(eq(r->fingerprint,a,20))goto done;
        if(eq(r->fingerprint,b,20)){
            if(group!=AR9287_KEY_HISTORY||!r->group||
               !eq(r->ap,p->ap,6)||!eq(r->station,p->station,6))goto done;
            group=i;if(r->floor>floor)floor=r->floor;
        }
    }
    if(s->used>=AR9287_KEY_HISTORY||(group==AR9287_KEY_HISTORY&&s->used+1>=AR9287_KEY_HISTORY))goto done;
    struct ar9287_key_record *r=&s->history[s->used++];
    cp(r->fingerprint,a,20);cp(r->ap,p->ap,6);cp(r->station,p->station,6);
    if(group==AR9287_KEY_HISTORY){
        group=s->used++;r=&s->history[group];r->group=1;
        cp(r->fingerprint,b,20);cp(r->ap,p->ap,6);cp(r->station,p->station,6);
    }
    s->history[group].floor=floor;s->group_slot=group;
    s->bank=(struct ar9287_link_keybank){.generation=g,.group_rx=floor,
        .gtk_index=(uint8_t)idx,.sequence=(uint16_t)s->next_sequence};
    cp(s->bank.tk,tk,16);cp(s->bank.gtk,gtk,16);s->staged=1;ok=1;
done:
    wipe(a,sizeof(a));wipe(b,sizeof(b));return ok;
}
static int station_m4(void *ctx,uint64_t g,const uint8_t *p,unsigned n){
    struct ar9287_station *s=ctx;const struct wpa2_join_peer *peer=&s->connection.join.peer;
    if(!s->staged||s->m4||g!=s->bank.generation||
       !station_key_guard(s,g,peer->ap,peer->station)||
       s->io->send_m4(s->io->ctx,g,p,n)!=1)return 0;
    s->m4=1;return 1;
}
static int station_open(void *ctx,uint64_t g){
    struct ar9287_station *s=ctx;const struct wpa2_join_peer *p=&s->connection.join.peer;
    if(!s->staged||!s->m4||g!=s->bank.generation||
       !station_key_guard(s,g,p->ap,p->station)||s->io->open_port(s->io->ctx,g)!=1)return 0;
    s->port=1;return 1;
}
static int station_revoke(void *ctx,uint64_t g){
    struct ar9287_station *s=ctx;
    s->port=0;
    if(s->staged&&s->group_slot<s->used&&s->bank.generation==g&&
       s->bank.group_rx>s->history[s->group_slot].floor)
        s->history[s->group_slot].floor=s->bank.group_rx;
    wipe(&s->bank,sizeof(s->bank));s->staged=0;s->m4=0;
    int ok=s->io&&s->io->data.revoke(s->io->data.ctx,g)==1;
    s->quarantine|=!ok;return ok;
}
static int station_data_guard(void *ctx,const struct wifi_net_identity *id,unsigned ch){
    struct ar9287_station *s=ctx;
    return s->io&&!s->quarantine&&s->staged&&s->port&&s->m4&&
        s->connection.phase==WPA2_CONNECT_SECURE&&s->bank.generation==id->generation&&
        s->io->data.guard(s->io->data.ctx,id,ch)==1;
}
static int station_tx(void *ctx,const struct wifi_net_identity *id,const uint8_t *p,size_t n){
    struct ar9287_station *s=ctx;
    return station_data_guard(s,id,s->connection.join.peer.channel)&&
        s->io->data.tx(s->io->data.ctx,id,p,n)==1;
}
static int station_rx(void *ctx,const struct wifi_net_identity *id,uint8_t *p,size_t n){
    struct ar9287_station *s=ctx;
    if(!station_data_guard(s,id,s->connection.join.peer.channel))return -1;
    return s->io->data.rx(s->io->data.ctx,id,p,n);
}
static int station_disconnect(void *ctx,uint64_t g){
    struct ar9287_station *s=ctx;
    if(g!=s->connection.generation)return 0;
    int ok=wpa2_connect_stop(&s->connection);
    s->quarantine|=!ok;return ok;
}
int ar9287_station_stop(struct ar9287_station *s){
    if(!s)return 0;
    int safe=ar9287_link_stop(&s->link);
    if(!wpa2_connect_stop(&s->connection))safe=0;
    if(s->staged||s->port) { /* invariant failure: erase and isolate */
        if(!station_revoke(s,s->connection.generation))safe=0;
        safe=0;
    }
    wipe(&s->bank,sizeof(s->bank));s->io=0;wipe(&s->eapol_io,sizeof(s->eapol_io));s->quarantine|=!safe;
    return safe&&!s->quarantine;
}
static int station_start(struct ar9287_station *s,const struct ar9287_station_io *o,
    uint64_t g,const struct wpa2_join_peer *p,const uint8_t *beacon,unsigned n,unsigned seq,
    const uint8_t *password,unsigned password_len,uint32_t timeout,
    int (*nonce)(void *,uint64_t,uint8_t [32])){
    if(!s||!nonce||s->quarantine||s->link.active||s->port||s->staged||s->io||
       s->link.quarantine||s->used>=AR9287_KEY_HISTORY||!network_link_available()||
       !o||!o->send_m4||!o->open_port||!o->data.guard||!o->data.tx||!o->data.rx||
       !o->data.revoke||!timeout||timeout>60000||!g||g<=s->connection.generation||
       seq>4094)return 0;
    s->io=o;s->next_sequence=(seq+4)&4095u;
    s->eapol_io=o->eapol;s->eapol_io.nonce=nonce;
    s->key_io=(struct wpa2_key_io){s,ninja_aes_unwrap,station_key_guard,stage_keys,
        station_m4,station_open,station_revoke};
    s->data_io=(struct ar9287_link_io){s,station_data_guard,station_tx,station_rx,station_disconnect};
    if(!wpa2_connect(&s->connection,&ninja_wpa2_crypto,&o->join,&s->key_io,&s->eapol_io,g,
                     p,beacon,n,seq,password,password_len)||
       !ar9287_link_start(&s->link,&s->connection.join,&s->connection.keys,&s->bank,
                         &ninja_ccmp_crypto,&s->data_io,timeout)){
        ar9287_station_stop(s);return 0;
    }
    return 1;
}
/* Production association always sources nonces from kernel CSPRNG,
 * never a radio-supplied callback or a synthetic fixture. */
int ar9287_station_start(struct ar9287_station *s,const struct ar9287_station_io *o,
    uint64_t g,const struct wpa2_join_peer *p,const uint8_t *beacon,unsigned n,unsigned seq,
    const uint8_t *password,unsigned password_len,uint32_t timeout){
    return station_start(s,o,g,p,beacon,n,seq,password,password_len,timeout,ninja_entropy_nonce);
}
#ifdef NINJA_STATION_TEST
int ar9287_station_start_fixture(struct ar9287_station *s,const struct ar9287_station_io *o,
    uint64_t g,const struct wpa2_join_peer *p,const uint8_t *beacon,unsigned n,unsigned seq,
    const uint8_t *password,unsigned password_len,uint32_t timeout){
    return station_start(s,o,g,p,beacon,n,seq,password,password_len,timeout,o?o->eapol.nonce:0);
}
#endif
enum network_link_state ar9287_station_poll(struct ar9287_station *s,struct network_lease *lease){
    if(!s){if(lease)wipe(lease,sizeof(*lease));return NETWORK_LINK_FAILED;}
    enum network_link_state state=ar9287_link_poll(&s->link,lease);
    if(state!=NETWORK_LINK_WAITING&&state!=NETWORK_LINK_LEASED){
        if(!ar9287_station_stop(s))state=NETWORK_LINK_FAILED;
    }
    return state;
}
