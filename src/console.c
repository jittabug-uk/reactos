#include "console.h"
/* Original compact uppercase 5x7 glyphs, sufficient for early diagnostics. */
static const uint8_t alphabet[36][7] = {
{14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
{30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
{14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
{7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
{17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
{30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
{17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
{30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
{14,17,17,15,1,1,14}
};
static uint8_t glyph(char c, unsigned r) {
    if (c>='a' && c<='z') c-=32;
    if (c>='A' && c<='Z') return alphabet[c-'A'][r];
    if (c>='0' && c<='9') return alphabet[c-'0'+26][r];
    switch(c) {
      case ' ': return 0; case '-': return r==3?31:0;
      case '_': return r==6?31:0; case '=': return (r==2||r==4)?31:0;
      case '.': return r==6?4:0; case ':': return (r==2||r==5)?4:0;
      case '/': return (uint8_t)(1u << (r*4/6));
      case '!': return (r<5||r==6)?4:0;
      case '+': return r==3?31:(r>=1&&r<=5?4:0);
      case '[': return r==0||r==6?14:8; case ']': return r==0||r==6?14:2;
      case '(': return r==0||r==6?2:4; case ')': return r==0||r==6?8:4;
      case '>': return (uint8_t)(16u >> (r<=3?r:6-r));
      case '<': return (uint8_t)(2u << (r<=3?r:6-r));
      case ',': return r==5?4:r==6?8:0;
      /* Shared printable ASCII punctuation, including all shifted
       * US/UK ASCII keys. Never use the fallback for a supported key. */
      case '&': { static const uint8_t rows[7]={12,18,20,8,21,18,13}; return rows[r]; }
      case '@': { static const uint8_t rows[7]={14,17,23,21,23,16,14}; return rows[r]; }
      case '#': { static const uint8_t rows[7]={10,10,31,10,31,10,10}; return rows[r]; }
      case '$': { static const uint8_t rows[7]={4,15,20,14,5,30,4}; return rows[r]; }
      case '*': { static const uint8_t rows[7]={0,21,14,31,14,21,0}; return rows[r]; }
      case ';': { static const uint8_t rows[7]={0,4,0,0,4,4,8}; return rows[r]; }
      case '\'': { static const uint8_t rows[7]={4,4,8,0,0,0,0}; return rows[r]; }
      case '"': { static const uint8_t rows[7]={10,10,0,0,0,0,0}; return rows[r]; }
      case '\\': { static const uint8_t rows[7]={16,16,8,4,2,1,1}; return rows[r]; }
      case '|': { static const uint8_t rows[7]={4,4,4,4,4,4,4}; return rows[r]; }
      case '~': { static const uint8_t rows[7]={0,0,9,22,0,0,0}; return rows[r]; }
      case '^': { static const uint8_t rows[7]={4,10,17,0,0,0,0}; return rows[r]; }
      case '`': { static const uint8_t rows[7]={8,4,0,0,0,0,0}; return rows[r]; }
      case '{': { static const uint8_t rows[7]={3,4,4,8,4,4,3}; return rows[r]; }
      case '}': { static const uint8_t rows[7]={24,4,4,2,4,4,24}; return rows[r]; }
      case '?': { static const uint8_t rows[7]={14,17,2,4,4,0,4}; return rows[r]; }
      case '%': { static const uint8_t rows[7]={25,26,2,4,8,11,19}; return rows[r]; }
      default: return r==0?14:r==1?17:r==2?2:r==3||r==4||r==6?4:0;
    }
}
static volatile uint8_t *pixels;
static volatile uint16_t *text;
static uint32_t width,height,stride,white,cols,rows,x,y;
static unsigned bytes, red_shift, green_shift, blue_shift;
static void clear_screen(void) {
    if (pixels) {
        for(uint32_t j=0;j<height;j++)
            for(uint32_t i=0;i<width*bytes;i++) pixels[(uint64_t)j*stride+i]=0;
    } else if(text) {
        for(uint32_t j=0;j<rows;j++)for(uint32_t i=0;i<cols;i++)
            text[(uint64_t)j*(stride/2)+i]=0x0720;
    }
    x=y=0;
}
void console_init(uint64_t addr,uint32_t pitch,uint32_t w,uint32_t h,
                  uint8_t bpp,uint8_t type,const uint8_t *rgb,int boot_efi) {
    pixels=0;text=0;x=y=0;
    if(type==1 && (bpp==24||bpp==32) && rgb && w>=160 && h>=90 &&
       w<=4096 && h<=2160 && pitch>=(uint64_t)w*(bpp/8) &&
       addr>=0x100000 && addr<0x100000000ULL &&
       (uint64_t)pitch*h <= 0x100000000ULL-addr) {
        for (unsigned i=0;i<6;i+=2) {
            if(rgb[i+1]!=8 || (rgb[i]&7) || rgb[i]+8>bpp) return;
        }
        if(rgb[0]==rgb[2]||rgb[0]==rgb[4]||rgb[2]==rgb[4])return;
        red_shift=rgb[0];green_shift=rgb[2];blue_shift=rgb[4];
        white=(255u<<rgb[0])|(255u<<rgb[2])|(255u<<rgb[4]);
        pixels=(volatile uint8_t *)(uintptr_t)addr;stride=pitch;width=w;height=h;
        bytes=bpp/8;cols=w/12;rows=h/16;
    } else if(type==2 && bpp==16 && w>=40 && w<=160 && h>=10 && h<=60 &&
              addr>=0xa0000 && addr<0xc0000 && pitch>=w*2 && !(pitch&1) &&
              (uint64_t)pitch*h <= 0xc0000-addr) {
        text=(volatile uint16_t *)(uintptr_t)addr;stride=pitch;cols=w;rows=h;
    } else if(!boot_efi && addr==0) {
        /* Only legacy firmware with no framebuffer tag: standard VGA text. */
        text=(volatile uint16_t *)0xb8000;stride=160;cols=80;rows=25;
    }
    clear_screen();
}
static void newline(void) {
    x=0;
    if(++y<rows)return;
    /* Scroll without allocating memory. */
    if(pixels) {
        uint32_t line=16*stride;
        uint32_t end=rows*line;
        for(uint32_t i=0;i<end-line;i++) pixels[i]=pixels[i+line];
        for(uint32_t i=end-line;i<end;i++) pixels[i]=0;
    } else if(text) {
        uint32_t s=stride/2;
        for(uint32_t j=1;j<rows;j++) for(uint32_t i=0;i<cols;i++)
            text[(j-1)*s+i]=text[j*s+i];
        for(uint32_t i=0;i<cols;i++)text[(rows-1)*s+i]=0x0720;
    }
    y=rows-1;
}
void console_clear(void) { clear_screen(); }
void console_char(char c) {
    if(!text && !pixels)return;
    if(c=='\b'){if(!x){if(!y)return;y--;x=cols;}x--;console_char(' ');x--;return;}
    if(c=='\r'){x=0;return;}
    if(c=='\n'){newline();return;}
    if(x>=cols)newline();
    if(text) text[y*(stride/2)+x]=0x0700|(uint8_t)c;
    else for(unsigned j=0;j<14;j++) for(unsigned i=0;i<10;i++) {
        uint32_t color=(glyph(c,j/2)&(1u<<(4-i/2)))?white:0;
        uint64_t pos=(uint64_t)(y*16+j)*stride+(uint64_t)(x*12+i)*bytes;
        for(unsigned b=0;b<bytes;b++)pixels[pos+b]=(uint8_t)(color>>(b*8));
    }
    x++;
}

/* Original user-supplied logo, converted without cropping to RGB565. */
extern const uint8_t ninja_logo_rgb565[640*320*2];
static uint32_t rgb_color(unsigned r,unsigned g,unsigned b){
    return (r<<red_shift)|(g<<green_shift)|(b<<blue_shift);
}
static void pixel(unsigned px,unsigned py,uint32_t color){
    uint64_t pos=(uint64_t)py*stride+(uint64_t)px*bytes;
    for(unsigned b=0;b<bytes;b++)pixels[pos+b]=(uint8_t)(color>>(8*b));
}
static void rectangle(unsigned left,unsigned top,unsigned w,unsigned h,uint32_t color){
    if(left>=width||top>=height)return;
    if(w>width-left)w=width-left;
    if(h>height-top)h=height-top;
    for(unsigned j=0;j<h;j++)for(unsigned i=0;i<w;i++)pixel(left+i,top+j,color);
}
static void centered(const char *str,unsigned top,unsigned scale,uint32_t color){
    unsigned n=0;while(str[n])n++;
    if(!n||n*6*scale>width||top+7*scale>height)return;
    unsigned left=(width-n*6*scale)/2;
    for(unsigned k=0;k<n;k++)for(unsigned j=0;j<7*scale;j++)
        for(unsigned i=0;i<5*scale;i++)
            if(glyph(str[k],j/scale)&(1u<<(4-i/scale)))
                pixel(left+k*6*scale+i,top+j,color);
}
int console_splash_begin(void){
    if(!pixels||width<320||height<200)return 0;
    clear_screen();
    unsigned w=width*4/5;
    if(w>height*11/10)w=height*11/10;
    w&=~1u;
    unsigned h=w/2,left=(width-w)/2,top=(height*7/10-h)/2;
    for(unsigned j=0;j<h;j++)for(unsigned i=0;i<w;i++){
        unsigned src=((j*320/h)*640+i*640/w)*2;
        unsigned v=ninja_logo_rgb565[src]|(unsigned)ninja_logo_rgb565[src+1]<<8;
        pixel(left+i,top+j,rgb_color(((v>>11)&31)*255/31,((v>>5)&63)*255/63,(v&31)*255/31));
    }
    centered("COPYRIGHT (C) 2027 NINJA-OS",height*9/10,width>=640?2:1,rgb_color(174,179,187));
    return 1;
}
void console_splash_progress(unsigned completed,unsigned total,const char *status){
    if(!pixels||width<320||height<200||!total)return;
    unsigned left=width/5,w=width-left*2,top=height*72/100,h=height/55;
    if(h<6)h=6;
    if(completed>total)completed=total;
    rectangle(left,top,w,h,rgb_color(150,150,157));
    rectangle(left+1,top+1,w-2,h-2,rgb_color(25,26,30));
    rectangle(left+1,top+1,(w-2)*completed/total,h-2,rgb_color(230,12,28));
    unsigned text_top=height*80/100;
    rectangle(0,text_top,width,16,0);
    centered(status,text_top,width>=640?2:1,white);
}

/* RGB backbuffer presentation. Desktop has no access to framebuffer MMIO
 * itself; the existing validated console retains the pitch/channel bounds. */
int console_graphics_size(unsigned *w,unsigned *h){
    if(!pixels)return 0;
    *w=width;*h=height;return 1;
}
uint8_t console_glyph_row(char c,unsigned r){return r<7?glyph(c,r):0;}
/* Clip in logical coordinates, then map to destination bounds using ceil:
 * floor(dest * source / destination) is inside the logical dirty rectangle.
 * The validated framebuffer pitch and pixel format are unchanged. */
static unsigned present_xmap[4096],present_ymap[2160];
static unsigned map_w,map_h,map_dst_w,map_dst_h;
static unsigned ceil_scaled(unsigned n,unsigned dst,unsigned src){
    return (unsigned)(((uint64_t)n*dst+src-1)/src);
}
int console_present_rect(const uint32_t *image,unsigned w,unsigned h,
                         unsigned left,unsigned top,unsigned rw,unsigned rh){
    if(!pixels||!image||!w||!h||w>1024||h>768)return 0;
    if(left>=w||top>=h||!rw||!rh)return 1;
    if(rw>w-left)rw=w-left;
    if(rh>h-top)rh=h-top;
    if(map_w!=w||map_h!=h||map_dst_w!=width||map_dst_h!=height){
        for(unsigned i=0;i<width;i++)present_xmap[i]=(unsigned)((uint64_t)i*w/width);
        for(unsigned j=0;j<height;j++)present_ymap[j]=(unsigned)((uint64_t)j*h/height);
        map_w=w;map_h=h;map_dst_w=width;map_dst_h=height;
    }
    unsigned x0=ceil_scaled(left,width,w),x1=ceil_scaled(left+rw,width,w);
    unsigned y0=ceil_scaled(top,height,h),y1=ceil_scaled(top+rh,height,h);
    int native=red_shift==16&&green_shift==8&&blue_shift==0;
    int aligned=bytes==4&&!(stride&3)&&!((uintptr_t)pixels&3);
    for(unsigned j=y0;j<y1;j++){
        const uint32_t *src=image+present_ymap[j]*w;
        volatile uint8_t *dst=pixels+(uint64_t)j*stride;
        if(aligned){
            volatile uint32_t *dst32=(volatile uint32_t *)dst;
            if(native){
                for(unsigned i=x0;i<x1;i++)dst32[i]=src[present_xmap[i]]&0xffffffu;
            }else{
                for(unsigned i=x0;i<x1;i++){
                    uint32_t c=src[present_xmap[i]];
                    dst32[i]=rgb_color((c>>16)&255,(c>>8)&255,c&255);
                }
            }
        }else{
            for(unsigned i=x0;i<x1;i++){
                uint32_t c=src[present_xmap[i]];
                c=native?c&0xffffffu:rgb_color((c>>16)&255,(c>>8)&255,c&255);
                for(unsigned b=0;b<bytes;b++)dst[(uint64_t)i*bytes+b]=(uint8_t)(c>>(8*b));
            }
        }
    }
    return 1;
}
int console_present(const uint32_t *image,unsigned w,unsigned h){
    return console_present_rect(image,w,h,0,0,w,h);
}
