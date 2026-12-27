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
