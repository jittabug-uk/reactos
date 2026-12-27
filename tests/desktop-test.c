#define _GNU_SOURCE
#include "desktop.h"
#include "console.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
static void capture(struct desktop *d,const char *path){
    const uint32_t *p=desktop_render(d);
    assert(p);
    FILE *f=fopen(path,"wb");assert(f);
    fprintf(f,"P6\n%d %d\n255\n",d->w,d->h);
    for(int i=0;i<d->w*d->h;i++){
        fputc(p[i]>>16&255,f);fputc(p[i]>>8&255,f);fputc(p[i]&255,f);
    }
    fclose(f);
}
static enum desktop_event point(struct desktop *d,int x,int y,unsigned b){
    return desktop_mouse(d,x-d->mx,y-d->my,b);
}
int main(void){
    struct desktop d;
    assert(!desktop_init(&d,320,200,0,0,""));
    assert(desktop_init(&d,1024,768,3930,18,"GenuineIntel"));
    assert(d.active==-1);
    capture(&d,"build/desktop-preview.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_F1)==DESKTOP_SYSTEM&&d.windows[0].open);
    int oldx=d.windows[0].x,oldy=d.windows[0].y;
    assert(desktop_key(&d,DESKTOP_KEY_RIGHT)==DESKTOP_MOVED&&d.windows[0].x==oldx+16);
    point(&d,d.windows[0].x+20,d.windows[0].y+12,1);
    assert(d.drag==0);assert(desktop_mouse(&d,52,38,1)==DESKTOP_MOVED);
    desktop_mouse(&d,0,0,0);assert(d.drag==-1&&d.windows[0].x==oldx+68&&d.windows[0].y==oldy+38);
    assert(point(&d,42,160,1)==DESKTOP_NOTES);point(&d,42,160,0);
    assert(d.windows[1].open&&d.active==1);
    const char *msg="Hello Ninja";
    for(unsigned i=0;msg[i];i++)assert(desktop_key(&d,msg[i])==DESKTOP_REDRAW);
    assert(!strcmp(d.notes,msg));desktop_key(&d,'\b');assert(!strcmp(d.notes,"Hello Ninj"));
    desktop_key(&d,'a');
    assert(desktop_key(&d,DESKTOP_KEY_F3)==DESKTOP_APPEARANCE);
    assert(desktop_key(&d,'2')==DESKTOP_WALLPAPER&&d.wallpaper==1);
    assert(desktop_key(&d,'1')==DESKTOP_WALLPAPER&&d.wallpaper==0);
    capture(&d,"build/desktop-windows.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_F5)==DESKTOP_CLOSED&&!d.windows[2].open);
    assert(desktop_key(&d,27)==DESKTOP_QUIT);
    /* Check exact clipping for narrow screen and 24-bit reverse channel order. */
    assert(desktop_init(&d,640,400,1000,2,"AuthenticAMD"));
    desktop_key(&d,DESKTOP_KEY_F3);
    for(unsigned i=0;i<100;i++)desktop_key(&d,DESKTOP_KEY_RIGHT);
    assert(d.windows[2].x+d.windows[2].w<=d.w);
    const uint32_t *p=desktop_render(&d);assert(p);
    unsigned pitch=640*3+13,size=pitch*400;
    uint8_t *fb=mmap(NULL,size+4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
    assert(fb!=MAP_FAILED);memset(fb,0xa5,size+4096);
    uint8_t rgb[6]={0,8,8,8,16,8};
    console_init((uintptr_t)fb,pitch,640,400,24,1,rgb,0);
    assert(console_present(p,640,400));
    for(unsigned y=0;y<400;y++)for(unsigned i=1920;i<pitch;i++)assert(fb[y*pitch+i]==0xa5);
    for(unsigned i=0;i<4096;i++)assert(fb[size+i]==0xa5);
    assert(fb[0]==(p[0]>>16&255)&&fb[1]==(p[0]>>8&255)&&fb[2]==(p[0]&255));
    assert(munmap(fb,size+4096)==0);
    puts("PASS: native desktop render, keyboard and mouse windows, focus, dragging, close, notes, wallpaper and framebuffer clipping");
}
