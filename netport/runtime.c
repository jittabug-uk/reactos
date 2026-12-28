#include <stdint.h>
#include <stddef.h>
/* Freestanding C library primitives required by lwIP. */
void *memcpy(void *dst,const void *src,size_t n){
    unsigned char *d=dst;const unsigned char *s=src;
    for(size_t i=0;i<n;i++)d[i]=s[i];
    return dst;
}
void *memmove(void *dst,const void *src,size_t n){
    unsigned char *d=dst;const unsigned char *s=src;
    if((uintptr_t)d>(uintptr_t)s){while(n){n--;d[n]=s[n];}}
    else for(size_t i=0;i<n;i++)d[i]=s[i];
    return dst;
}
void *memset(void *dst,int v,size_t n){
    unsigned char *d=dst;for(size_t i=0;i<n;i++)d[i]=(unsigned char)v;return dst;
}
int memcmp(const void *a,const void *b,size_t n){
    const unsigned char *p=a,*q=b;
    for(size_t i=0;i<n;i++){if(p[i]!=q[i])return (int)p[i]-(int)q[i];}return 0;
}
size_t strlen(const char *s){size_t n=0;while(s[n])n++;return n;}
int strcmp(const char *a,const char *b){
    while(*a&&*a==*b){a++;b++;}return (unsigned char)*a-(unsigned char)*b;
}
int strncmp(const char *a,const char *b,size_t n){
    while(n&&*a&&*a==*b){a++;b++;n--;}return n?(unsigned char)*a-(unsigned char)*b:0;
}
/* lwIP's interface-name parser uses atoi; saturate instead of overflowing. */
int atoi(const char *s){
    unsigned n=0;int neg=0;
    while(*s==' '||(*s>='\t'&&*s<='\r'))s++;
    if(*s=='-'||*s=='+'){neg=*s=='-';s++;}
    unsigned limit=neg?2147483648u:2147483647u;
    while(*s>='0'&&*s<='9'){
        unsigned d=(unsigned)(*s-'0');
        if(n>(limit-d)/10){n=limit;break;}
        n=n*10+d;s++;
    }
    return neg?(n==2147483648u?(-2147483647-1):-(int)n):(int)n;
}
