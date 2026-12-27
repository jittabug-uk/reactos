#define _GNU_SOURCE
#include "console.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
extern const uint8_t ninja_logo_rgb565[];
static unsigned color(unsigned i,unsigned j){
    unsigned src=(j*640+i)*2;
    unsigned v=ninja_logo_rgb565[src]|(unsigned)ninja_logo_rgb565[src+1]<<8;
    return (((v>>11)&31)*255/31)<<16 | (((v>>5)&63)*255/63)<<8 | (v&31)*255/31;
}
int main(void){
    const unsigned w=1024,h=768,pitch=w*4+32;
    uint8_t *fb=mmap(NULL,pitch*h+4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
    assert(fb!=MAP_FAILED);
    uint8_t rgb[6]={16,8,8,8,0,8};
    memset(fb,0xA5,pitch*h+4096);
    console_init((uintptr_t)fb,pitch,w,h,32,1,rgb,0);
    assert(console_splash_begin());
    console_splash_progress(5,5,"STARTING NINJA-OS");
    unsigned lw=(w*4/5)&~1u,lh=lw/2,left=(w-lw)/2,top=(h*7/10-lh)/2;
    for(unsigned y=0;y<lh;y++)for(unsigned x=0;x<lw;x++){
        unsigned c=color(x*640/lw,y*320/lh);uint8_t *p=fb+(y+top)*pitch+(x+left)*4;
        assert(p[0]==(c&255)&&p[1]==((c>>8)&255)&&p[2]==(c>>16)&&p[3]==0);
    }
    for(unsigned y=0;y<h;y++)for(unsigned x=w*4;x<pitch;x++)assert(fb[y*pitch+x]==0xA5);
    for(unsigned i=0;i<4096;i++)assert(fb[pitch*h+i]==0xA5);
    unsigned p=(h*72/100+2)*pitch+(w/5+2)*4;
    assert(fb[p]==28&&fb[p+1]==12&&fb[p+2]==230);
    FILE *f=fopen("build/splash-preview.ppm","wb");assert(f);
    fprintf(f,"P6\n%u %u\n255\n",w,h);
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
        uint8_t *p=fb+y*pitch+x*4;fputc(p[2],f);fputc(p[1],f);fputc(p[0],f);
    }
    fclose(f);
    console_clear();console_char('A');
    /* 24-bit, reverse channel order, narrower framebuffer and padded pitch. */
    const unsigned w2=320,h2=200,p2=w2*3+13;
    uint8_t reverse[6]={0,8,8,8,16,8};
    memset(fb,0xA5,pitch*h+4096);
    console_init((uintptr_t)fb,p2,w2,h2,24,1,reverse,0);
    assert(console_splash_begin());
    console_splash_progress(2,5,"MEMORY INITIALIZED");
    for(unsigned y=0;y<h2;y++)for(unsigned x=w2*3;x<p2;x++)assert(fb[y*p2+x]==0xA5);
    unsigned pos=(h2*72/100+2)*p2+(w2/5+2)*3;
    assert(fb[pos]==230&&fb[pos+1]==12&&fb[pos+2]==28);
    assert(munmap(fb,pitch*h+4096)==0);
    puts("PASS: user logo pixel-exact scaling, progress, 24/32-bit channel order, framebuffer bounds");
}
