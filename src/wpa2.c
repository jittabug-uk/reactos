/* Independent protocol framing based on IEEE 802.11i conventions and
 * hostap public wpa_common documentation. Crypto supplied by a provider;
 * no home-grown hash, cipher, random generator or live transport. */
#include "wpa2.h"
#include <stddef.h>
static void wipe(void *p,unsigned n){volatile uint8_t *d=p;while(n--)*d++=0;}
static void cp(uint8_t *d,const uint8_t *s,unsigned n){while(n--)*d++=*s++;}
static int cmp(const uint8_t *a,const uint8_t *b,unsigned n){
    while(n--){if(*a!=*b)return *a>*b?1:-1;a++;b++;}return 0;
}
static int eq(const uint8_t *a,const uint8_t *b,unsigned n){
    unsigned x=0;while(n--)x|=*a++^*b++;return x==0;
}
static int nonzero(const uint8_t *p,unsigned n){unsigned x=0;while(n--)x|=*p++;return x!=0;}
static int unicast(const uint8_t *p){return p&&!(p[0]&1u)&&nonzero(p,6);}
static unsigned be16(const uint8_t *p){return (unsigned)p[0]<<8|p[1];}
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static const uint8_t rsn[]={1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2};
int wpa2_rsn_profile(const uint8_t *p,unsigned n){
    if(!p||(n!=18&&n!=20&&n!=22&&n!=26)||!eq(p,rsn,sizeof(rsn)))return 0;
    if(n==18)return 1;
    /* Only ordinary replay-counter capabilities and optional MFPC.
     * Reject required PMF, preauthentication, no-pairwise and extensions. */
    if((p[18]&~0xbcu)||p[19])return 0;
    if(n==20)return 1;
    if(p[20]||p[21])return 0; /* no PMKID cache */
    if(n==22)return 1;
    static const uint8_t bip[]={0,15,172,6};
    return (p[18]&0x80u)&&eq(p+22,bip,4);
}
static int hex(uint8_t ch){
    if(ch>='0'&&ch<='9')return ch-'0';
    if(ch>='a'&&ch<='f')return ch-'a'+10;
    if(ch>='A'&&ch<='F')return ch-'A'+10;
    return -1;
}
int wpa2_pmk(const struct wpa2_crypto *c,const uint8_t *pw,unsigned pn,
             const uint8_t *ssid,unsigned sn,uint8_t out[32]){
    if(!out)return 0;
    wipe(out,32);
    if(!pw||!ssid||!sn||sn>32||pn<8||pn>64)return 0;
    if(pn==64){
        for(unsigned i=0;i<32;i++){
            int a=hex(pw[2*i]),b=hex(pw[2*i+1]);
            if(a<0||b<0){wipe(out,32);return 0;}
            out[i]=(uint8_t)(a*16+b);
        }
        return 1;
    }
    for(unsigned i=0;i<pn;i++)if(pw[i]<32||pw[i]>126)return 0;
    if(!c||!c->pbkdf2_sha1||!c->pbkdf2_sha1(c->ctx,pw,pn,ssid,sn,out)){
        wipe(out,32);return 0;
    }
    return 1;
}
void wpa2_clear(struct wpa2_session *s){if(s)wipe(s,sizeof(*s));}
static int fail(struct wpa2_session *s){if(s){wpa2_clear(s);s->phase=WPA2_FAILED;}return 0;}
int wpa2_begin(struct wpa2_session *s,const struct wpa2_crypto *c,
               const uint8_t *ie,unsigned in,const uint8_t *ssid,unsigned sn,
               const uint8_t *pw,unsigned pn,const uint8_t ap[6],const uint8_t sta[6],
               const uint8_t nonce[32]){
    if(!s)return 0;
    /* One shot. Caller must explicitly clear before starting fresh. */
    if(s->phase!=WPA2_IDLE)return fail(s);
    wpa2_clear(s);
    if(!c||!c->hmac_sha1||!wpa2_rsn_profile(ie,in)||!unicast(ap)||!unicast(sta)||
       eq(ap,sta,6)||!nonce||!nonzero(nonce,32)||!wpa2_pmk(c,pw,pn,ssid,sn,s->pmk))return fail(s);
    cp(s->ap,ap,6);cp(s->station,sta,6);cp(s->snonce,nonce,32);
    cp(s->rsn,ie,in);s->rsn_len=(uint8_t)in;
    s->phase=WPA2_WAIT_M1;return 1;
}
/* EAPOL header 4 bytes, RSN key descriptor fixed 95 bytes.
 * Accept exactly the declared frame, without Ethernet padding. */
static int frame(const uint8_t *p,unsigned n,unsigned info){
    return p&&n>=99&&n<=WPA2_EAPOL_MAX&&(p[0]==1||p[0]==2)&&p[1]==3&&
           be16(p+2)==n-4&&p[4]==2&&be16(p+5)==info&&be16(p+7)==16&&
           be16(p+97)==n-99;
}
static int peer(const struct wpa2_session *s,const uint8_t *ap,const uint8_t *sta){
    return ap&&sta&&eq(s->ap,ap,6)&&eq(s->station,sta,6);
}
static int derive(struct wpa2_session *s,const struct wpa2_crypto *c){
    static const uint8_t label[]="Pairwise key expansion";
    uint8_t b[100]={0},digest[20]={0};unsigned pos=sizeof(label);
    cp(b,label,sizeof(label));
    int order=cmp(s->ap,s->station,6);
    cp(b+pos,order<0?s->ap:s->station,6);pos+=6;
    cp(b+pos,order<0?s->station:s->ap,6);pos+=6;
    order=cmp(s->anonce,s->snonce,32);
    cp(b+pos,order<0?s->anonce:s->snonce,32);pos+=32;
    cp(b+pos,order<0?s->snonce:s->anonce,32);pos+=32;
    int ok=1;
    for(unsigned i=0;i<3;i++){
        b[pos]=(uint8_t)i;
        if(!c->hmac_sha1(c->ctx,s->pmk,32,b,pos+1,digest)){ok=0;break;}
        cp(s->ptk+i*20,digest,i==2?8:20);
    }
    wipe(b,sizeof(b));wipe(digest,sizeof(digest));wipe(s->pmk,32);return ok;
}
int wpa2_m1(struct wpa2_session *s,const struct wpa2_crypto *c,const uint8_t ap[6],
            const uint8_t sta[6],const uint8_t *p,unsigned n,uint8_t out[WPA2_M2_BYTES]){
    if(out)wipe(out,WPA2_M2_BYTES);
    if(!s||!out||s->phase!=WPA2_WAIT_M1||!c||!c->hmac_sha1||!peer(s,ap,sta)||
       !frame(p,n,0x008a)||n!=99||!nonzero(p+17,32)||eq(p+17,s->snonce,32)||
       nonzero(p+49,48))return fail(s);
    cp(s->replay,p+9,8);cp(s->anonce,p+17,32);
    if(!derive(s,c))return fail(s);
    out[0]=p[0];out[1]=3;put16(out+2,WPA2_M2_BYTES-4);out[4]=2;
    put16(out+5,0x010a); /* pairwise + MIC + version 2; RSN key length zero */
    cp(out+9,s->replay,8);cp(out+17,s->snonce,32);put16(out+97,22);
    out[99]=48;out[100]=20;cp(out+101,rsn,sizeof(rsn));
    uint8_t digest[20]={0};
    int ok=c->hmac_sha1(c->ctx,s->ptk,16,out,WPA2_M2_BYTES,digest);
    if(ok)cp(out+81,digest,16);
    wipe(digest,sizeof(digest));
    if(!ok){wipe(out,WPA2_M2_BYTES);return fail(s);}
    s->phase=WPA2_WAIT_M3;return 1;
}
static int m3_verified(struct wpa2_session *s,const struct wpa2_crypto *c,const uint8_t ap[6],
            const uint8_t sta[6],const uint8_t *p,unsigned n){
    if(!s||s->phase!=WPA2_WAIT_M3||!c||!c->hmac_sha1||!peer(s,ap,sta)||
       !frame(p,n,0x13ca)||cmp(p+9,s->replay,8)<=0||!eq(p+17,s->anonce,32)||
       nonzero(p+49,16)||nonzero(p+73,8)||n-99<24||(n-99)%8)return fail(s);
    uint8_t b[WPA2_EAPOL_MAX],digest[20]={0};
    cp(b,p,n);wipe(b+81,16);
    int ok=c->hmac_sha1(c->ctx,s->ptk,16,b,n,digest)&&eq(digest,p+81,16);
    wipe(digest,sizeof(digest));wipe(b,sizeof(b));
    return ok;
}
int wpa2_m3(struct wpa2_session *s,const struct wpa2_crypto *c,const uint8_t ap[6],
            const uint8_t sta[6],const uint8_t *p,unsigned n){
    int ok=m3_verified(s,c,ap,sta,p,n);
    /* Even success cannot install keys or acknowledge M3. Delete PMK/PTK
     * and nonces, never expose a connected state or permit reinstallation. */
    if(!ok)return fail(s);
    wpa2_clear(s);s->phase=WPA2_M3_MIC_OK;return 1;
}

/* Strict RSN + single CCMP GTK KDE. Exact RSN bytes from the verified
 * association prevent profile substitution. No IGTK, PMKID or extensions.
 * RFC3394 key-data padding is a vendor element marker followed by zeros. */
static int gtk_parse(const struct wpa2_session *s,const uint8_t *p,unsigned n,
                     uint8_t gtk[16],unsigned *index)
{
    unsigned pos=0,seen_rsn=0,seen_gtk=0;
    static const uint8_t kde[]={0,15,172,1};
    while(pos<n){
        unsigned left=n-pos;
        if(p[pos]==0xdd&&left<=7&&!nonzero(p+pos+1,left-1))break;
        if(left<2)return 0;
        unsigned id=p[pos],len=p[pos+1];pos+=2;
        if(len>n-pos)return 0;
        if(id==48){
            if(seen_rsn||len!=s->rsn_len||!eq(p+pos,s->rsn,len))return 0;
            seen_rsn=1;
        }else if(id==221){
            if(seen_gtk||len!=22||!eq(p+pos,kde,4)||(p[pos+4]&~3u)||p[pos+5])return 0;
            *index=p[pos+4]&3u;
            cp(gtk,p+pos+6,16);seen_gtk=1;
        }else return 0;
        pos+=len;
    }
    return seen_rsn&&seen_gtk;
}
int wpa2_keys_disconnect(struct wpa2_keys *k)
{
    if(!k)return 0;
    if(k->phase==WPA2_KEYS_CLOSED)return 1;
    if(!k->io||!k->io->revoke||!k->io->revoke(k->io->ctx,k->generation)){
        k->phase=WPA2_KEYS_QUARANTINED;return 0;
    }
    k->phase=WPA2_KEYS_CLOSED;k->io=NULL;return 1;
}
int wpa2_install_m3(struct wpa2_session *s,const struct wpa2_crypto *c,
    struct wpa2_keys *k,const struct wpa2_key_io *io,uint64_t generation,
    const uint8_t ap[6],const uint8_t sta[6],const uint8_t *p,unsigned n)
{
    uint8_t data[WPA2_EAPOL_MAX]={0},gtk[16]={0},m4[WPA2_M4_BYTES]={0},digest[20]={0};
    unsigned idx=0;int ok=0;
    /* Never touch a previously installed generation, even on a duplicate
     * authenticated M3. No automatic retransmission or rekey support. */
    if(!k||k->phase!=WPA2_KEYS_CLOSED||!generation||generation<=k->generation||
       !io||!io->unwrap||!io->guard||!io->stage||!io->send_m4||!io->open_port||!io->revoke)
        return fail(s);
    if(!m3_verified(s,c,ap,sta,p,n)||nonzero(p+71,2)||
       !io->guard(io->ctx,generation,s->ap,s->station))return fail(s);
    k->generation=generation;k->io=io;k->phase=WPA2_KEYS_STAGING;
    if(!io->unwrap(io->ctx,s->ptk+16,p+99,n-99,data)||
       !gtk_parse(s,data,n-107,gtk,&idx))goto done;
    m4[0]=p[0];m4[1]=3;put16(m4+2,WPA2_M4_BYTES-4);m4[4]=2;
    put16(m4+5,0x030a);cp(m4+9,p+9,8); /* key length/data length zero */
    if(!c->hmac_sha1(c->ctx,s->ptk,16,m4,sizeof(m4),digest))goto done;
    cp(m4+81,digest,16);
    if(!io->guard(io->ctx,generation,s->ap,s->station)||
       !io->stage(io->ctx,generation,s->ptk+32,gtk,idx,p+65)||
       !io->guard(io->ctx,generation,s->ap,s->station)||
       !io->send_m4(io->ctx,generation,m4,sizeof(m4))||
       !io->guard(io->ctx,generation,s->ap,s->station)||
       !io->open_port(io->ctx,generation))goto done;
    k->phase=WPA2_KEYS_READY;ok=1;
done:
    wipe(data,sizeof(data));wipe(gtk,sizeof(gtk));wipe(m4,sizeof(m4));wipe(digest,sizeof(digest));
    wpa2_clear(s);
    if(ok)s->phase=WPA2_KEYS_MODELED;
    else{(void)wpa2_keys_disconnect(k);s->phase=WPA2_FAILED;}
    return ok;
}


/* Narrow infrastructure STA management exchange. IEEE 802.11 management
 * framing, independent implementation. The join backend remains separate
 * from the passive survey and the controlled port. No RF or secrets here. */
static unsigned jle16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static void jput16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static int jfcs(const uint8_t *p,unsigned n){
    if(!p||n<4)return 0;
    n-=4;uint32_t c=UINT32_MAX;
    for(unsigned i=0;i<n;i++){c^=p[i];for(unsigned k=0;k<8;k++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}
    c=~c;
    for(unsigned i=0;i<4;i++)if(p[n+i]!=(uint8_t)(c>>(8*i)))return 0;
    return 1;
}
static int jheader(const uint8_t *f,unsigned n,unsigned type,const struct wpa2_join_peer *p,int beacon){
    static const uint8_t broadcast[]={255,255,255,255,255,255};
    return n>=28&&n<=WPA2_JOIN_FRAME_MAX&&f[0]==type&&!(f[1]&~8u)&&!(f[22]&15u)&&
        eq(f+4,beacon?broadcast:p->station,6)&&eq(f+10,p->ap,6)&&eq(f+16,p->ap,6)&&jfcs(f,n);
}
static const uint8_t jrates[]={2,4,11,22,12,18,24,36,48,72,96,108};
struct join_ies {
    unsigned ssid,ds,ht,rsn,rates,ext,n;
    uint8_t selected[12],ap_rsn[26],rsn_len;
};
static int jies(struct join_ies *v,const struct wpa2_join_peer *p,
    const uint8_t *f,unsigned n,int beacon){
    *v=(struct join_ies){0};
    while(n){
        if(n<2||f[1]>n-2)return 0;
        unsigned id=f[0],len=f[1];const uint8_t *d=f+2;
        if(id==0&&beacon){
            if(v->ssid++||len!=p->ssid_len||!eq(d,p->ssid,len))return 0;
        }else if(id==3){
            if(v->ds++||len!=1||d[0]!=p->channel)return 0;
        }else if(id==61){
            if(v->ht++||len!=22||d[0]!=p->channel)return 0;
        }else if(id==48){
            if(v->rsn++||!wpa2_rsn_profile(d,len))return 0;
            cp(v->ap_rsn,d,len);v->rsn_len=(uint8_t)len;
        }else if(id==1||id==50){
            if(!len||(id==1&&(v->rates++||len>8))||(id==50&&v->ext++))return 0;
            for(unsigned i=0;i<len;i++){
                unsigned r=d[i]&127u,k=0;
                while(k<sizeof(jrates)&&jrates[k]!=r)k++;
                if(k==sizeof(jrates)){if(d[i]&128u)return 0;continue;}
                for(unsigned j=0;j<v->n;j++)if((v->selected[j]&127u)==r)return 0;
                if(v->n==sizeof(v->selected))return 0;
                v->selected[v->n++]=d[i];
            }
        }
        f+=2+len;n-=2+len;
    }
    if(beacon&&(!v->ssid||!v->rsn||(!v->ds&&!v->ht)))return 0;
    if(!v->rates)return 0;
    /* This narrow initial transmitter supports management rate 6 Mbps. */
    for(unsigned i=0;i<v->n;i++)if((v->selected[i]&127u)==12)return 1;
    return 0;
}
static unsigned jrequest(uint8_t *f,const struct wpa2_join_peer *p,
    const struct join_ies *v,unsigned sequence,int assoc){
    wipe(f,128);f[0]=assoc?0:0xb0;
    cp(f+4,p->ap,6);cp(f+10,p->station,6);cp(f+16,p->ap,6);
    jput16(f+22,sequence<<4);
    if(!assoc){jput16(f+26,1);return 30;}
    jput16(f+24,0x0011); /* ESS + privacy, long preamble/slot */
    jput16(f+26,1); /* listen interval */
    unsigned pos=28;
    f[pos++]=0;f[pos++]=p->ssid_len;cp(f+pos,p->ssid,p->ssid_len);pos+=p->ssid_len;
    unsigned nr=v->n>8?8:v->n;
    f[pos++]=1;f[pos++]=(uint8_t)nr;cp(f+pos,v->selected,nr);pos+=nr;
    if(v->n>nr){f[pos++]=50;f[pos++]=(uint8_t)(v->n-nr);cp(f+pos,v->selected+nr,v->n-nr);pos+=v->n-nr;}
    /* Exactly the same STA RSN IE as the M2 sender above. AP RSN bytes
     * are separately retained for M3 verification, never echoed as STA. */
    f[pos++]=48;f[pos++]=20;cp(f+pos,rsn,sizeof(rsn));pos+=20;
    return pos;
}
static int jguard(const struct wpa2_join *j,const struct wpa2_join_io *o){
    return o->guard(o->ctx,j->generation,&j->peer)==1;
}
static int jresponse(struct wpa2_join *j,const struct wpa2_join_io *o,
    const struct join_ies *beacon,int assoc){
    uint8_t f[WPA2_JOIN_FRAME_MAX];
    for(unsigned i=0;i<WPA2_JOIN_POLLS;i++){
        if(!jguard(j,o))return 0;
        int n=o->recv(o->ctx,j->generation,f,sizeof(f));
        if(n<0||(unsigned)n>sizeof(f)||!jguard(j,o))return 0;
        if(n>=24&&f[0]==(assoc?0x10:0xb0)&&eq(f+4,j->peer.station,6)&&
            eq(f+10,j->peer.ap,6)&&eq(f+16,j->peer.ap,6)){
            if(!jheader(f,(unsigned)n,assoc?0x10:0xb0,&j->peer,0)||n<34)return 0;
            if(!assoc)return n==34&&jle16(f+24)==0&&jle16(f+26)==2&&jle16(f+28)==0;
            unsigned capability=jle16(f+24),aid=jle16(f+28);
            struct join_ies v;
            if((capability&0x13u)!=0x11||jle16(f+26)!=0||(aid&0xc000u)!=0xc000u||
               !(aid&0x3fffu)||(aid&0x3fffu)>2007||
               !jies(&v,&j->peer,f+30,(unsigned)n-34,0))return 0;
            if(v.rsn&&(v.rsn_len!=beacon->rsn_len||!eq(v.ap_rsn,beacon->ap_rsn,v.rsn_len)))return 0;
            /* Router response cannot add an unsupported or unadvertised
             * required basic rate relative to the request. */
            for(unsigned k=0;k<v.n;k++)if(v.selected[k]&128u){
                unsigned found=0;
                for(unsigned z=0;z<beacon->n;z++)if((v.selected[k]&127u)==(beacon->selected[z]&127u))found=1;
                if(!found)return 0;
            }
            j->aid=(uint16_t)(aid&0x3fffu);return 1;
        }
        if(!o->wait(o->ctx))return 0;
    }
    return 0;
}
static int jabort(struct wpa2_join *j,const struct wpa2_join_io *o){
    int ok=o->abort(o->ctx,j->generation)==1;
    uint64_t g=j->generation;wipe(j,sizeof(*j));j->generation=g;
    j->phase=ok?WPA2_JOIN_FAILED:WPA2_JOIN_QUARANTINED;return 0;
}
static int join_beacon(const struct wpa2_join_peer *p,const uint8_t *beacon,unsigned n,struct join_ies *v){
    return p&&unicast(p->ap)&&unicast(p->station)&&!eq(p->ap,p->station,6)&&
       p->ssid_len&&p->ssid_len<=32&&p->channel>=1&&p->channel<=13&&beacon&&n>=42&&
       jheader(beacon,n,0x80,p,1)&&(jle16(beacon+34)&0x13u)==0x11&&
       jies(v,p,beacon+36,n-40,1);
}
int wpa2_join_beacon_valid(const struct wpa2_join_peer *p,const uint8_t *beacon,unsigned n){
    struct join_ies v;
    return join_beacon(p,beacon,n,&v);
}
int wpa2_join_run(struct wpa2_join *j,const struct wpa2_join_io *o,uint64_t generation,
    const struct wpa2_join_peer *p,const uint8_t *beacon,unsigned n,unsigned seq){
    if(!j||!o||!o->guard||!o->send||!o->recv||!o->wait||!o->abort||!p||
       (j->phase!=WPA2_JOIN_IDLE&&j->phase!=WPA2_JOIN_FAILED)||!generation||
       generation<=j->generation||seq>4094)return 0;
    struct join_ies v;
    if(!join_beacon(p,beacon,n,&v))return 0;
    *j=(struct wpa2_join){.phase=WPA2_JOIN_AUTH,.generation=generation,.peer=*p,.io=o};
    cp(j->ap_rsn,v.ap_rsn,v.rsn_len);j->ap_rsn_len=v.rsn_len;
    uint8_t f[128];unsigned len=jrequest(f,p,&v,seq,0);
    if(!jguard(j,o)||o->send(o->ctx,generation,f,len)!=1||!jresponse(j,o,&v,0))return jabort(j,o);
    j->phase=WPA2_JOIN_ASSOC;len=jrequest(f,p,&v,seq+1,1);
    if(!jguard(j,o)||o->send(o->ctx,generation,f,len)!=1||!jresponse(j,o,&v,1)||!jguard(j,o))return jabort(j,o);
    j->phase=WPA2_JOIN_ACCEPTED;return 1;
}
int wpa2_join_disconnect(struct wpa2_join *j,const struct wpa2_join_io *o){
    if(!j||!o||!o->abort||j->io!=o||j->phase!=WPA2_JOIN_ACCEPTED)return 0;
    (void)jabort(j,o);
    if(j->phase==WPA2_JOIN_QUARANTINED)return 0;
    j->phase=WPA2_JOIN_IDLE;return 1;
}


/* Receive raw infrastructure data only from the associated BSSID and
 * station. Verify FCS here as well as the DMA backend; ignore unrelated
 * traffic but never treat a malformed selected-peer handshake as valid. */
static int connect_guard(const struct wpa2_connection *c,const struct wpa2_eapol_io *o){
    return c->join.phase==WPA2_JOIN_ACCEPTED&&c->join.generation==c->generation&&
        o->guard(o->ctx,c->generation,&c->join.peer)==1;
}
static int connect_rx(const struct wpa2_connection *c,const struct wpa2_eapol_io *o,
                      uint8_t *payload,unsigned *bytes){
    uint8_t f[WPA2_EAPOL_MAX+36];
    static const uint8_t llc[]={0xaa,0xaa,3,0,0,0,0x88,0x8e};
    const struct wpa2_join_peer *p=&c->join.peer;
    int ok=0;
    for(unsigned i=0;i<WPA2_CONNECT_POLLS;i++){
        if(!connect_guard(c,o))break;
        int n=o->recv(o->ctx,c->generation,f,sizeof(f));
        if(!connect_guard(c,o)||n<0||n>(int)sizeof(f))break;
        if(n>=36&&f[0]==8&&(f[1]&~8u)==2&&eq(f+4,p->station,6)&&
           eq(f+10,p->ap,6)&&eq(f+16,p->ap,6)&&!(f[22]&15u)&&
           eq(f+24,llc,sizeof(llc))){
            if(!jfcs(f,(unsigned)n)||n<135)break;
            *bytes=(unsigned)n-36;
            cp(payload,f+32,*bytes);ok=1;break;
        }
        if(o->wait(o->ctx)!=1)break;
    }
    wipe(f,sizeof(f));return ok;
}
int wpa2_connect_stop(struct wpa2_connection *c){
    if(!c)return 0;
    /* Close the controlled port before aborting association, but attempt
     * both independent revocations even if the first one fails. */
    int ok=c->keys.phase!=WPA2_KEYS_QUARANTINED;
    if(ok&&!wpa2_keys_disconnect(&c->keys))ok=0;
    if(c->join.phase==WPA2_JOIN_ACCEPTED&&
       !wpa2_join_disconnect(&c->join,c->join.io))ok=0;
    if(c->join.phase==WPA2_JOIN_QUARANTINED||c->phase==WPA2_CONNECT_QUARANTINED)ok=0;
    c->phase=ok?WPA2_CONNECT_IDLE:WPA2_CONNECT_QUARANTINED;return ok;
}
int wpa2_connect(struct wpa2_connection *c,const struct wpa2_crypto *crypto,
    const struct wpa2_join_io *jio,const struct wpa2_key_io *kio,const struct wpa2_eapol_io *o,
    uint64_t generation,const struct wpa2_join_peer *p,const uint8_t *beacon,unsigned n,
    unsigned sequence,const uint8_t *password,unsigned password_len){
    if(!c||!crypto||!crypto->hmac_sha1||!jio||!jio->guard||!jio->send||!jio->recv||!jio->wait||!jio->abort||
       !kio||!kio->unwrap||!kio->guard||!kio->stage||!kio->send_m4||!kio->open_port||!kio->revoke||
       !o||!o->guard||!o->nonce||
       !o->recv||!o->send_m2||!o->wait||!p||!password||password_len<8||password_len>64||
       (c->phase!=WPA2_CONNECT_IDLE&&c->phase!=WPA2_CONNECT_FAILED)||
       c->keys.phase!=WPA2_KEYS_CLOSED||!generation||generation<=c->generation||
       generation<=c->join.generation||generation<=c->keys.generation)return 0;
    struct wpa2_session session={0};
    uint8_t nonce[32]={0},payload[WPA2_EAPOL_MAX]={0},m2[WPA2_M2_BYTES]={0};
    unsigned bytes=0;int ok=0;
    c->generation=generation;c->phase=WPA2_CONNECT_JOIN;
    /* Entropy refusal before association, never fall back to a clock. */
    if(o->nonce(o->ctx,generation,nonce)!=1||!nonzero(nonce,sizeof(nonce))||
       !wpa2_join_run(&c->join,jio,generation,p,beacon,n,sequence)||
       !connect_guard(c,o))goto done;
    c->phase=WPA2_CONNECT_M1;
    if(!wpa2_begin(&session,crypto,c->join.ap_rsn,c->join.ap_rsn_len,
        p->ssid,p->ssid_len,password,password_len,p->ap,p->station,nonce)||
       !connect_rx(c,o,payload,&bytes)||
       !wpa2_m1(&session,crypto,p->ap,p->station,payload,bytes,m2)||
       !connect_guard(c,o)||o->send_m2(o->ctx,generation,m2,sizeof(m2))!=1||
       !connect_guard(c,o))goto done;
    c->phase=WPA2_CONNECT_M3;
    if(!connect_rx(c,o,payload,&bytes)||!connect_guard(c,o)||
       !wpa2_install_m3(&session,crypto,&c->keys,kio,generation,p->ap,p->station,payload,bytes))goto done;
    c->phase=WPA2_CONNECT_SECURE;ok=1;
done:
    wipe(nonce,sizeof(nonce));wipe(payload,sizeof(payload));wipe(m2,sizeof(m2));wpa2_clear(&session);
    if(!ok&&wpa2_connect_stop(c))c->phase=WPA2_CONNECT_FAILED;
    return ok;
}
