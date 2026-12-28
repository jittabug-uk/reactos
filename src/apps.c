#include "apps.h"
static int literal(const uint8_t *p,unsigned n,const char *s){
    unsigned i=0;while(s[i]){if(i>=n||p[i]!=(uint8_t)s[i])return 0;i++;}
    return i==n;
}
static int line(const uint8_t *p,unsigned n,unsigned *at,unsigned *start,unsigned *len){
    *start=*at;while(*at<n&&p[*at]!='\n')(*at)++;
    *len=*at-*start;
    if(*at==n)return 0;
    (*at)++;return 1;
}
static unsigned lower(unsigned c){return c>='A'&&c<='Z'?c+32:c;}
static int same(const char *a,const char *b){
    while(*a&&*b&&lower((unsigned char)*a)==lower((unsigned char)*b)){a++;b++;}
    return !*a&&!*b;
}
int app_install(struct app_catalog *c,const uint8_t *p,unsigned n){
    if(!c||!p||!n||n>APP_PACKAGE_MAX)return -1;
    unsigned at=0,start,len;
    struct ninja_app a={0};
    if(!line(p,n,&at,&start,&len)||!literal(p+start,len,"NINJAAPP1"))return -1;
    if(!line(p,n,&at,&start,&len))return -1;
    if(literal(p+start,len,"CARD"))a.kind=APP_CARD;
    else if(literal(p+start,len,"COUNTER"))a.kind=APP_COUNTER;
    else return -1;
    if(!line(p,n,&at,&start,&len)||!len||len>APP_TITLE_MAX||p[start]==' '||p[start+len-1]==' ')return -1;
    for(unsigned i=0;i<len;i++){
        unsigned ch=p[start+i];
        if(!((ch>='A'&&ch<='Z')||(ch>='a'&&ch<='z')||(ch>='0'&&ch<='9')||ch==' '||ch=='-'||ch=='_'))return -1;
        a.title[i]=(char)ch;
    }
    if(!line(p,n,&at,&start,&len)||at!=n||!len||len>APP_BODY_MAX)return -1;
    for(unsigned i=0;i<len;i++){
        unsigned ch=p[start+i];if(ch<32||ch>126)return -1;a.body[i]=(char)ch;
    }
    int slot=-1;
    for(unsigned i=0;i<APP_LIMIT;i++){
        if(c->entries[i].kind&&same(c->entries[i].title,a.title))return -1;
        if(!c->entries[i].kind&&slot<0)slot=(int)i;
    }
    if(slot>=0)c->entries[slot]=a;
    return slot;
}
int app_install_demo(struct app_catalog *c){
    static const uint8_t p[]="NINJAAPP1\nCOUNTER\nNinja Counter\nCount with the button or space key.\n";
    return app_install(c,p,sizeof(p)-1);
}
int app_remove(struct app_catalog *c,unsigned i){
    if(!c||i>=APP_LIMIT||!c->entries[i].kind)return 0;
    c->entries[i]=(struct ninja_app){0};return 1;
}
int app_increment(struct app_catalog *c,unsigned i){
    if(!c||i>=APP_LIMIT||c->entries[i].kind!=APP_COUNTER||c->entries[i].count>=999999)return 0;
    c->entries[i].count++;return 1;
}

/* Versioned, bounded, endian-independent catalog encoding. Reuse package
 * validation during decoding. Never replace the live catalog on failure. */
static unsigned bounded_len(const char *s,unsigned max){
    for(unsigned i=0;i<=max;i++)if(!s[i])return i;
    return max+1;
}
int app_catalog_decode(struct app_catalog *dst,const uint8_t *p,unsigned n){
    if(!dst||!p||n<8||n>APP_CATALOG_MAX||!literal(p,8,"NACAT001"))return 0;
    struct app_catalog temp={0};
    unsigned at=8;
    for(unsigned i=0;i<APP_LIMIT;i++){
        if(n-at<7)return 0;
        unsigned kind=p[at++];uint32_t count=0;
        for(unsigned j=0;j<4;j++)count|=(uint32_t)p[at++]<<(8*j);
        unsigned title=p[at++],body=p[at++];
        if(!kind){if(count||title||body)return 0;continue;}
        if((kind!=APP_CARD&&kind!=APP_COUNTER)||count>999999||
           (kind==APP_CARD&&count)||!title||title>APP_TITLE_MAX||
           !body||body>APP_BODY_MAX||title+body>n-at)return 0;
        /* Exclude embedded line terminators; app_install validates characters. */
        for(unsigned j=0;j<title+body;j++)if(p[at+j]<32||p[at+j]>126)return 0;
        uint8_t package[APP_PACKAGE_MAX];unsigned k=0;
        const char *head=kind==APP_CARD?"NINJAAPP1\nCARD\n":"NINJAAPP1\nCOUNTER\n";
        while(*head)package[k++]=(uint8_t)*head++;
        for(unsigned j=0;j<title;j++)package[k++]=p[at++];
        package[k++]='\n';
        for(unsigned j=0;j<body;j++)package[k++]=p[at++];
        package[k++]='\n';
        int slot=app_install(&temp,package,k);
        if(slot<0||(unsigned)slot>i)return 0;
        if((unsigned)slot!=i){temp.entries[i]=temp.entries[slot];temp.entries[slot]=(struct ninja_app){0};}
        temp.entries[i].count=count;
    }
    if(at!=n)return 0;
    *dst=temp;return 1;
}
unsigned app_catalog_encode(const struct app_catalog *c,uint8_t out[APP_CATALOG_MAX]){
    if(!c||!out)return 0;
    unsigned at=0;
    for(const char *p="NACAT001";*p;p++)out[at++]=(uint8_t)*p;
    for(unsigned i=0;i<APP_LIMIT;i++){
        const struct ninja_app *a=&c->entries[i];
        unsigned title=bounded_len(a->title,APP_TITLE_MAX),body=bounded_len(a->body,APP_BODY_MAX);
        if(a->kind>APP_COUNTER||title>APP_TITLE_MAX||body>APP_BODY_MAX)return 0;
        out[at++]=(uint8_t)a->kind;
        for(unsigned j=0;j<4;j++)out[at++]=(uint8_t)(a->count>>(8*j));
        out[at++]=(uint8_t)title;out[at++]=(uint8_t)body;
        for(unsigned j=0;j<title;j++)out[at++]=(uint8_t)a->title[j];
        for(unsigned j=0;j<body;j++)out[at++]=(uint8_t)a->body[j];
    }
    struct app_catalog checked;
    return app_catalog_decode(&checked,out,at)?at:0;
}
