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
