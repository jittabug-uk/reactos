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
      default: return r==0?14:r==1?17:r==2?2:r==3||r==4||r==6?4:0;
    }
}
static volatile uint8_t *pixels;
static volatile uint16_t *text;
static uint32_t width,height,stride,white,cols,rows,x,y;
static unsigned bytes;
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
