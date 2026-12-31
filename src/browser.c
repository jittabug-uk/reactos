#include "browser.h"

static unsigned lower(unsigned c){return c>='A'&&c<='Z'?c+32:c;}
static int match(const uint8_t *p,size_t n,const char *s){
    size_t i=0;while(s[i]&&i<n&&lower(p[i])==(unsigned char)s[i])i++;
    return i==n&&!s[i];
}
static int prefix(const char *p,const char *s){while(*s){if(lower((unsigned char)*p++)!=(unsigned char)*s++)return 0;}return 1;}
static int alnum(unsigned c){c=lower(c);return (c>='a'&&c<='z')||(c>='0'&&c<='9');}
static int hex(unsigned c){c=lower(c);return (c>='0'&&c<='9')||(c>='a'&&c<='f');}
enum browser_url_status browser_url_parse(const char *url,struct browser_target *out){
    if(!url||!out)return BROWSER_URL_BAD;
    unsigned n=0;while(n<=BROWSER_URL_MAX&&url[n])n++;
    if(n>BROWSER_URL_MAX)return BROWSER_URL_BAD;
    int secure=prefix(url,"https://");
    if(!secure&&!prefix(url,"http://"))return BROWSER_URL_BAD;
    unsigned i=secure?8:7,h=0,label=0;
    struct browser_target t={0};
    while(i<n&&url[i]!='/'&&url[i]!='?'){
        unsigned c=(unsigned char)url[i++];
        if(h>=253||(!alnum(c)&&c!='-'&&c!='.'))return BROWSER_URL_BAD;
        if(c=='.'){if(!label||t.host[h-1]=='-')return BROWSER_URL_BAD;label=0;}
        else {if(!label&&c=='-')return BROWSER_URL_BAD;if(++label>63)return BROWSER_URL_BAD;}
        t.host[h++]=(char)lower(c);
    }
    if(!label||t.host[h-1]=='-')return BROWSER_URL_BAD;
    unsigned j=0;if(i==n||url[i]=='?')t.path[j++]='/';
    for(;i<n;i++){
        unsigned c=(unsigned char)url[i];
        if(c<=32||c>=127||c=='#'||c=='\\'||c=='<'||c=='>'||c=='"')return BROWSER_URL_BAD;
        if(c=='%'&&(i+2>=n||!hex(url[i+1])||!hex(url[i+2])))return BROWSER_URL_BAD;
        t.path[j++]=(char)c;
    }
    *out=t;return secure?BROWSER_URL_HTTPS:BROWSER_URL_HTTP;
}
static int url_append(char *out,unsigned *at,const char *p,size_t n){
    if(n>BROWSER_URL_MAX-*at)return 0;
    for(size_t i=0;i<n;i++)out[(*at)++]=p[i];
    out[*at]=0;return 1;
}
static size_t str_len(const char *p){size_t n=0;while(p[n])n++;return n;}
int browser_address(const char *url,char out[BROWSER_URL_MAX+1]){
    if(!url||!out)return 0;
    size_t n=0;while(n<=BROWSER_URL_MAX&&url[n])n++;
    if(!n||n>BROWSER_URL_MAX)return 0;
    char result[BROWSER_URL_MAX+1];unsigned at=0;struct browser_target t;
    if(!prefix(url,"https://")&&!prefix(url,"http://")&&!url_append(result,&at,"https://",8))return 0;
    if(!url_append(result,&at,url,n)||browser_url_parse(result,&t)==BROWSER_URL_BAD)return 0;
    for(unsigned i=0;i<=at;i++)out[i]=result[i];
    return 1;
}
int browser_redirect_url(const char *current,const uint8_t *location,size_t n,char out[BROWSER_URL_MAX+1]){
    if(!current||!location||!out||!n||n>BROWSER_URL_MAX)return 0;
    struct browser_target old,target;
    enum browser_url_status from=browser_url_parse(current,&old);
    if(from==BROWSER_URL_BAD)return 0;
    for(size_t i=0;i<n;i++)if(location[i]<=32||location[i]>=127)return 0;
    char result[BROWSER_URL_MAX+1];unsigned at=0;
    if(location[0]=='/'){
        if(n>1&&location[1]=='/')return 0; /* no ambiguous network-path references */
        const char *scheme=from==BROWSER_URL_HTTPS?"https://":"http://";
        if(!url_append(result,&at,scheme,str_len(scheme))||!url_append(result,&at,old.host,str_len(old.host)))return 0;
    }
    if(!url_append(result,&at,(const char *)location,n))return 0;
    enum browser_url_status to=browser_url_parse(result,&target);
    if(to==BROWSER_URL_BAD||(from==BROWSER_URL_HTTPS&&to!=BROWSER_URL_HTTPS))return 0;
    /* Reject immediate same-target loops, even if scheme/host case differs. */
    if(from==to&&match((const uint8_t *)old.host,str_len(old.host),target.host)){
        unsigned i=0;while(old.path[i]&&old.path[i]==target.path[i])i++;
        if(old.path[i]==target.path[i])return 0;
    }
    for(unsigned i=0;i<=at;i++)out[i]=result[i];
    return 1;
}
static void append(struct browser_page *o,unsigned c){
    if(o->length==BROWSER_TEXT_MAX){o->truncated=1;return;}
    o->text[o->length++]=(char)c;o->text[o->length]=0;
}
static void newline(struct browser_page *o){
    if(o->length&&o->text[o->length-1]==' '){o->text[--o->length]=0;}
    if(o->length&&o->text[o->length-1]!='\n')append(o,'\n');
}
static void textchar(struct browser_page *o,unsigned c,int html){
    if(c=='\r')return;
    if(c=='\n'&&!html){newline(o);return;}
    if(c=='\n'||c=='\t'||c==' '){
        if(o->length&&o->text[o->length-1]!=' '&&o->text[o->length-1]!='\n')append(o,' ');
    }else append(o,c>=32&&c<127?c:'?');
}
static int tag_is(const uint8_t *p,size_t n,const char *s){return match(p,n,s);}
static int block(const uint8_t *p,size_t n){
    return tag_is(p,n,"p")||tag_is(p,n,"div")||tag_is(p,n,"br")||tag_is(p,n,"li")||
           tag_is(p,n,"tr")||tag_is(p,n,"section")||tag_is(p,n,"article")||
           (n==2&&lower(p[0])=='h'&&p[1]>='1'&&p[1]<='6');
}
static const char *hidden(const uint8_t *p,size_t n){
    static const char *const names[]={"script","style","head","template","iframe","object","svg","math","noscript"};
    for(unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++)if(tag_is(p,n,names[i]))return names[i];
    return 0;
}
static int ws(unsigned c){return c==' '||c=='\t'||c=='\r'||c=='\n'||c=='\f';}
/* Only explicitly typed text from a complete, strict HTTP response.
 * Duplicate Content-Type is ambiguous; unknown and binary types refused. */
enum browser_media browser_content_type(const uint8_t *p,size_t n){
    if(!p||n<4||n>2048)return BROWSER_MEDIA_UNSUPPORTED;
    enum browser_media type=BROWSER_MEDIA_UNSUPPORTED;unsigned seen=0;
    size_t pos=0;
    while(pos+1<n&&!(p[pos]==13&&p[pos+1]==10))pos++;
    if(pos+1>=n)return BROWSER_MEDIA_UNSUPPORTED;
    pos+=2;
    while(pos+1<n){
        if(p[pos]==13&&p[pos+1]==10)return pos+2==n?type:BROWSER_MEDIA_UNSUPPORTED;
        size_t a=pos;while(pos+1<n&&!(p[pos]==13&&p[pos+1]==10))pos++;
        if(pos+1>=n)return BROWSER_MEDIA_UNSUPPORTED;
        size_t colon=a;while(colon<pos&&p[colon]!=':')colon++;
        if(colon==pos)return BROWSER_MEDIA_UNSUPPORTED;
        if(match(p+a,colon-a,"content-type")){
            if(seen++)return BROWSER_MEDIA_UNSUPPORTED;
            size_t v=colon+1,z=v;while(v<pos&&ws(p[v]))v++;
            z=v;while(z<pos&&p[z]!=';'&&!ws(p[z]))z++;
            if(match(p+v,z-v,"text/html"))type=BROWSER_MEDIA_HTML;
            else if(match(p+v,z-v,"text/plain"))type=BROWSER_MEDIA_TEXT;
            while(z<pos&&ws(p[z]))z++;
            if(z<pos&&p[z]!=';')return BROWSER_MEDIA_UNSUPPORTED;
        }
        pos+=2;
    }
    return BROWSER_MEDIA_UNSUPPORTED;
}
int browser_extract(enum browser_media media,const uint8_t *p,size_t n,struct browser_page *o){
    if(!p||!o||n>16384||(media!=BROWSER_MEDIA_TEXT&&media!=BROWSER_MEDIA_HTML))return 0;
    o->length=o->truncated=0;o->text[0]=0;
    if(media==BROWSER_MEDIA_TEXT){for(size_t i=0;i<n;i++)textchar(o,p[i],0);return 1;}
    const char *skip=0;
    for(size_t i=0;i<n;){
        if(p[i]=='<'){
            if(i+3<n&&p[i+1]=='!'&&p[i+2]=='-'&&p[i+3]=='-'){
                i+=4;while(i+2<n&&(p[i]!='-'||p[i+1]!='-'||p[i+2]!='>'))i++;
                if(i+2>=n)break;
                i+=3;continue;
            }
            size_t j=i+1;int closing=j<n&&p[j]=='/';if(closing)j++;
            size_t a=j;while(j<n&&(alnum(p[j])||p[j]=='-'||p[j]==':'))j++;
            size_t len=j-a;
            if(skip){
                if(!closing||!match(p+a,len,skip)||j>=n||(!ws(p[j])&&p[j]!='>')){i++;continue;}
            }
            if(!len&&j<n&&p[j]!='!'&&p[j]!='?'){textchar(o,p[i++],1);continue;}
            unsigned quote=0;size_t k=j;
            for(;k<n;k++){
                unsigned c=p[k];
                if(quote){if(c==quote)quote=0;}
                else if(c=='"'||c=='\'')quote=c;
                else if(c=='>')break;
            }
            if(k==n)break;
            i=k+1;
            if(skip){skip=0;continue;}
            if(!closing){skip=hidden(p+a,len);if(skip)continue;}
            if(block(p+a,len))newline(o);
            continue;
        }
        if(skip){i++;continue;}
        if(p[i]=='&'){
            size_t j=i+1;while(j<n&&j-i<=8&&p[j]!=';'&&p[j]!='<'&&!ws(p[j]))j++;
            if(j<n&&p[j]==';'){
                const uint8_t *s=p+i+1;size_t l=j-i-1;unsigned c=0;
                if(match(s,l,"amp"))c='&';else if(match(s,l,"lt"))c='<';
                else if(match(s,l,"gt"))c='>';else if(match(s,l,"quot"))c='"';
                else if(match(s,l,"#39")||match(s,l,"apos"))c='\'';
                else if(match(s,l,"nbsp"))c=' ';
                if(c){textchar(o,c,1);i=j+1;continue;}
            }
        }
        textchar(o,p[i++],1);
    }
    return 1;
}
unsigned browser_row(const struct browser_page *p,unsigned at,unsigned cols,char *line,unsigned cap){
    if(!p||!line||!cap||!cols||p->length>BROWSER_TEXT_MAX||at>=p->length){if(line&&cap)line[0]=0;return at;}
    if(cols>=cap)cols=cap-1;
    if(!cols){line[0]=0;return at;}
    unsigned n=0;while(at<p->length&&n<cols&&p->text[at]!='\n')line[n++]=p->text[at++];
    if(at<p->length&&p->text[at]=='\n')at++;
    line[n]=0;return at;
}
