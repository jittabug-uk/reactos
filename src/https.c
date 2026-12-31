#include "https.h"
static void wipe(void *p,size_t n){volatile uint8_t *d=p;while(n--)*d++=0;}
static void copy(uint8_t *p,const uint8_t *q,size_t n){while(n--)*p++=*q++;}
static int alpha(unsigned c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z');}
int https_target_valid(const char *host,const char *path){
    if(!host||!path||path[0]!='/')return 0;
    unsigned i=0,label=0,has_alpha=0;
    for(;host[i];i++){
        unsigned c=(unsigned char)host[i];
        if(i>=253)return 0;
        if(c=='.'){
            if(!label||host[i-1]=='-')return 0;
            label=0;continue;
        }
        if(!alpha(c)&&!(c>='0'&&c<='9')&&c!='-')return 0;
        if(!label&&c=='-')return 0;
        if(++label>63)return 0;
        has_alpha|=alpha(c);
    }
    if(!i||!label||host[i-1]=='-'||!has_alpha)return 0; /* DNS names only */
    for(i=0;path[i];i++)if(i>=700||(unsigned char)path[i]<=32||(unsigned char)path[i]>=127||path[i]=='#')return 0;
    return 1;
}
int https_provider_valid(const struct https_provider *p){
    return p&&p->begin&&p->handshake&&p->verified&&p->write&&p->read&&p->end;
}
static int append(struct https_session *s,const char *p){
    while(*p){if(s->request_len>=sizeof(s->request)-1)return 0;s->request[s->request_len++]=*p++;}return 1;
}
static void finish(struct https_session *s,int ok){
    if(s->begun)s->provider.end(s->provider.context);
    s->begun=0;wipe(&s->provider,sizeof(s->provider));wipe(&s->io,sizeof(s->io));
    wipe(s->request,sizeof(s->request));wipe(s->host,sizeof(s->host));s->request_len=s->sent=0;
    if(!ok){wipe(s->response,sizeof(s->response));s->used=s->body_len=s->body_offset=0;}
    s->phase=ok?HTTPS_DONE:HTTPS_FAILED;
}
void https_cancel(struct https_session *s){if(s)finish(s,0);}
int https_start(struct https_session *s,const struct https_provider *p,const struct https_io *io,
                const char *host,const char *path,uint32_t now,uint32_t timeout){
    if(!s||s->begun||!https_provider_valid(p)||!io||!io->send||!io->recv||
       !timeout||timeout>60000||!https_target_valid(host,path))return 0;
    wipe(s,sizeof(*s));s->provider=*p;s->io=*io;s->start=now;s->timeout=timeout;
    for(unsigned i=0;host[i];i++)s->host[i]=host[i];
    if(!append(s,"GET ")||!append(s,path)||!append(s," HTTP/1.0\r\nHost: ")||
       !append(s,host)||!append(s,"\r\nConnection: close\r\nAccept-Encoding: identity\r\n\r\n")){
        finish(s,0);return 0;
    }
    /* end() also runs when begin partly initializes then fails. */
    s->begun=1;
    if(s->provider.begin(s->provider.context,s->host,&s->io)!=1){finish(s,0);return 0;}
    s->phase=HTTPS_HANDSHAKE;return 1;
}
enum https_phase https_poll(struct https_session *s,uint32_t now){
    if(!s)return HTTPS_FAILED;
    if(!s->begun)return s->phase;
    if((uint32_t)(now-s->start)>=s->timeout){finish(s,0);return s->phase;}
    void *ctx=s->provider.context;
    if(s->phase==HTTPS_HANDSHAKE){
        int n=s->provider.handshake(ctx);
        if(n==0)return s->phase;
        if(n!=1||s->provider.verified(ctx)!=1){finish(s,0);return s->phase;}
        s->phase=HTTPS_SEND;return s->phase;
    }
    if(s->provider.verified(ctx)!=1){finish(s,0);return s->phase;}
    if(s->phase==HTTPS_SEND){
        size_t left=s->request_len-s->sent;
        int n=s->provider.write(ctx,(const uint8_t *)s->request+s->sent,left);
        if(n==HTTPS_IO_WAIT)return s->phase;
        if(n<=0||(size_t)n>left){finish(s,0);return s->phase;}
        s->sent+=(unsigned)n;
        if(s->sent==s->request_len)s->phase=HTTPS_RECEIVE;
        return s->phase;
    }
    if(s->phase==HTTPS_RECEIVE){
        uint8_t piece[1024];
        int n=s->provider.read(ctx,piece,sizeof(piece));
        if(n==HTTPS_IO_WAIT){wipe(piece,sizeof(piece));return s->phase;}
        if(n<0||(size_t)n>sizeof(piece)||(size_t)n>sizeof(s->response)-s->used){
            wipe(piece,sizeof(piece));finish(s,0);return s->phase;
        }
        copy(s->response+s->used,piece,(size_t)n);s->used+=(unsigned)n;wipe(piece,sizeof(piece));
        size_t off=0,len=0;int r=network_http_decode(s->response,s->used,n==0,&off,&len);
        if(r<0){finish(s,0);return s->phase;}
        /* Require authenticated close_notify even for Content-Length.
         * This deliberately rejects peers that close TCP without TLS alert. */
        if(!n){
            if(r!=1&&r!=2){finish(s,0);return s->phase;}
            s->body_offset=(unsigned)off;s->body_len=(unsigned)len;finish(s,1);
            if(r==2)s->phase=HTTPS_REDIRECT;
        }
        return s->phase;
    }
    finish(s,0);return s->phase;
}
