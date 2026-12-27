#include "desktop.h"
#include "console.h"
/* All drawing is into a bounded, native RGB RAM backbuffer. No disk I/O. */
static uint32_t canvas[DESKTOP_W*DESKTOP_H];
/* Saved-under cursor: normal pointer motion must not repaint the wallpaper. */
#define CURSOR_W 9
#define CURSOR_H 18
static struct {
    struct desktop_rect area;
    unsigned w,h;
    int valid;
    uint32_t saved[CURSOR_W*CURSOR_H];
} cursor;
static uint32_t backdrop[DESKTOP_W*DESKTOP_H];
static int backdrop_w,backdrop_h,backdrop_theme=-1;
extern const uint8_t ninja_logo_rgb565[640*320*2];
static const char *titles[3]={"SYSTEM","NOTES","APPEARANCE"};
static const char *shortcuts[3]={"F1","F2","F3"};
static const uint32_t accents[3]={0xe64249,0x53a3d9,0xb98ce9};
static int min(int a,int b){return a<b?a:b;}
static int max(int a,int b){return a>b?a:b;}
static int clamp(int v,int low,int high){return max(low,min(v,high));}
static void rect(const struct desktop *d,int x,int y,int w,int h,uint32_t c){
    int x0=max(0,x),y0=max(0,y),x1=min(d->w,x+w),y1=min(d->h,y+h);
    for(int j=y0;j<y1;j++)for(int i=x0;i<x1;i++)canvas[j*d->w+i]=c;
}
static void label(const struct desktop *d,int x,int y,const char *s,int scale,uint32_t color){
    for(;*s;s++,x+=6*scale){
        if(x>=d->w)break;
        for(int j=0;j<7;j++){
            uint8_t bits=console_glyph_row(*s,(unsigned)j);
            for(int i=0;i<5;i++)if(bits&(1u<<(4-i)))rect(d,x+i*scale,y+j*scale,scale,scale,color);
        }
    }
}
static void number(const struct desktop *d,int x,int y,unsigned v,int scale,uint32_t color){
    char str[11];unsigned n=0;
    do{str[n++]=(char)('0'+v%10);v/=10;}while(v);
    for(unsigned i=0;i<n/2;i++){char c=str[i];str[i]=str[n-1-i];str[n-1-i]=c;}
    str[n]=0;label(d,x,y,str,scale,color);
}
static int hit(int x,int y,int l,int t,int w,int h){return x>=l&&y>=t&&x-l<w&&y-t<h;}
static void focus(struct desktop *d,int id){
    int at=0;while(at<2&&d->z[at]!=id)at++;
    for(int i=at;i<2;i++)d->z[i]=d->z[i+1];
    d->z[2]=id;d->active=id;
}
static enum desktop_event open_window(struct desktop *d,int id){
    d->windows[id].open=1;focus(d,id);
    return (enum desktop_event)(DESKTOP_SYSTEM+id);
}
static void close_window(struct desktop *d,int id){
    d->windows[id].open=0;d->active=-1;d->drag=-1;
    for(int i=2;i>=0;i--)if(d->windows[d->z[i]].open){d->active=d->z[i];break;}
}
static void move_window(struct desktop *d,int id,int x,int y){
    struct desktop_window *v=&d->windows[id];
    v->x=clamp(x,94,d->w-v->w-8);
    v->y=clamp(y,42,d->h-v->h-36);
}
int desktop_init(struct desktop *d,unsigned w,unsigned h,unsigned mem,unsigned pci,const char *vendor){
    if(!d||w<640||h<400)return 0;
    if(w>DESKTOP_W){h=(uint64_t)h*DESKTOP_W/w;w=DESKTOP_W;}
    if(h>DESKTOP_H){w=(uint64_t)w*DESKTOP_H/h;h=DESKTOP_H;}
    if(w<640||h<400)return 0;
    *d=(struct desktop){0};d->w=(int)w;d->h=(int)h;d->mx=d->w/2;d->my=d->h/2;
    d->free_mib=mem;d->pci_devices=pci;d->active=-1;d->drag=-1;d->pointer_speed=2;
    cursor.valid=0;
    for(unsigned i=0;i<12&&vendor&&vendor[i];i++)d->vendor[i]=vendor[i];
    for(int i=0;i<3;i++){
        d->z[i]=i;d->windows[i].w=min(526,d->w-126);
        d->windows[i].h=min(i==1?342:284,d->h-92);
        move_window(d,i,118+i*44,65+i*38);
    }
    return 1;
}
static void wallpaper(const struct desktop *d){
    /* Cache the costly scaled logo and gradient for window drags. */
    if(backdrop_w==d->w&&backdrop_h==d->h&&backdrop_theme==d->wallpaper){
        for(int i=0;i<d->w*d->h;i++)canvas[i]=backdrop[i];
        return;
    }
    int ww=min(d->w-140,780),hh=ww/2;
    if(hh>d->h-110){hh=d->h-110;ww=hh*2;}
    for(int y=0;y<d->h;y++){
        unsigned shade=10+(unsigned)(y*12/d->h);
        uint32_t c=d->wallpaper==1?(shade<<16)|((shade+7)<<8)|(shade+14):
                   d->wallpaper==2?((shade+9)<<16)|(shade<<8)|(shade+10):
                   ((shade+5)<<16)|(shade<<8)|(shade+1);
        rect(d,0,y,d->w,1,c);
    }
    int lx=94+(d->w-94-ww)/2,ly=(d->h-hh)/2;
    for(int y=0;y<hh;y++)for(int x=0;x<ww;x++){
        unsigned src=((y*320/hh)*640+x*640/ww)*2;
        unsigned v=ninja_logo_rgb565[src]|(unsigned)ninja_logo_rgb565[src+1]<<8;
        unsigned r=((v>>11)&31)*255/31,g=((v>>5)&63)*255/63,b=(v&31)*255/31;
        if(r+g+b>20)canvas[(ly+y)*d->w+lx+x]=(r<<16)|(g<<8)|b;
    }
    for(int i=0;i<d->w*d->h;i++)backdrop[i]=canvas[i];
    backdrop_w=d->w;backdrop_h=d->h;backdrop_theme=d->wallpaper;
}
static void icon(const struct desktop *d,int id,int x,int y,uint32_t color){
    if(id==0){rect(d,x,y,24,16,color);rect(d,x+2,y+2,20,12,0x1c222c);rect(d,x+9,y+16,6,5,color);rect(d,x+4,y+21,16,2,color);}
    if(id==1){rect(d,x+3,y,19,24,color);rect(d,x+6,y+3,13,18,0x1c222c);for(int k=0;k<3;k++)rect(d,x+8,y+6+5*k,9,2,color);}
    if(id==2){rect(d,x,y+2,24,20,color);rect(d,x+2,y+4,20,16,0x1c222c);rect(d,x+5,y+7,5,5,color);rect(d,x+11,y+13,8,4,color);}
}
static void draw_window(const struct desktop *d,int id){
    const struct desktop_window *v=&d->windows[id];
    int x=v->x,y=v->y,w=v->w,h=v->h;
    uint32_t a=accents[d->wallpaper];
    rect(d,x+6,y+7,w,h,0x090b10);rect(d,x,y,w,h,0x38424e);rect(d,x+1,y+1,w-2,h-2,0x1b212a);
    rect(d,x+1,y+1,w-2,35,id==d->active?0x303b49:0x282e38);
    rect(d,x+1,y+1,4,35,id==d->active?a:0x566170);
    label(d,x+16,y+12,titles[id],2,0xf1f4f9);
    rect(d,x+w-34,y+6,25,24,0x4a313b);label(d,x+w-26,y+12,"X",2,0xffc8ce);
    if(id==0){
        label(d,x+20,y+52,"NINJA-OS / 0.14.1",2,a);
        label(d,x+20,y+79,"INDEPENDENT X86-64 KERNEL",1,0xb7c3d5);
        rect(d,x+20,y+99,w-40,1,0x394450);
        label(d,x+20,y+116,"CPU VENDOR",1,0xaebacb);label(d,x+155,y+113,d->vendor,2,0xf0f3f8);
        label(d,x+20,y+147,"FREE MEMORY (MIB)",1,0xaebacb);number(d,x+155,y+144,d->free_mib,2,0xf0f3f8);
        label(d,x+20,y+178,"PCI DEVICES",1,0xaebacb);number(d,x+155,y+175,d->pci_devices,2,0xf0f3f8);
        label(d,x+20,y+h-25,"NATIVE FRAMEBUFFER / NO DISK WRITES",1,0x9daac0);
    }else if(id==1){
        label(d,x+18,y+49,"RAM NOTE - NOT SAVED TO DISK",1,0xaebacb);
        rect(d,x+16,y+68,w-32,h-100,0x10151d);
        int cols=(w-48)/12,rows=(h-120)/18,c=0,row=0;
        for(unsigned i=0;i<d->note_len&&row<rows;i++){
            char ch=d->notes[i];
            if(ch=='\n'){c=0;row++;continue;}
            if(c==cols){c=0;row++;}
            if(row>=rows)break;
            char s[2]={ch,0};label(d,x+24+c*12,y+77+row*18,s,2,0xe8edf5);c++;
        }
        if(row<rows&&c<cols&&id==d->active)rect(d,x+24+c*12,y+77+row*18,2,14,a);
        label(d,x+18,y+h-21,"TYPE TO EDIT",1,0xaebacb);number(d,x+w-65,y+h-21,d->note_len,1,0xaebacb);
    }else{
        label(d,x+18,y+52,"CHOOSE YOUR BACKDROP",1,0xb7c3d5);
        int cell=(w-64)/3;
        for(int i=0;i<3;i++){
            int l=x+18+i*(cell+13);
            rect(d,l,y+77,cell,72,i==d->wallpaper?accents[i]:0x414b5a);
            rect(d,l+3,y+80,cell-6,66,i==1?0x152633:i==2?0x281b31:0x231417);
            rect(d,l+12,y+104,cell-24,4,accents[i]);
            label(d,l+9,y+156,i==0?"CRIMSON":i==1?"STEEL":"VIOLET",1,0xe3e9f2);
        }
        label(d,x+18,y+176,"POINTER SPEED",1,0xb7c3d5);
        for(int i=0;i<3;i++){
            int l=x+18+i*(cell+13);
            rect(d,l,y+190,cell,27,d->pointer_speed==i+1?a:0x414b5a);
            rect(d,l+2,y+192,cell-4,23,0x202833);
            label(d,l+8,y+200,i==0?"4 - 1X":i==1?"5 - 2X":"6 - 3X",1,0xf1f4f9);
        }
        label(d,x+18,y+h-25,"1-3 BACKDROP / 4-6 POINTER SPEED",1,0xaebacb);
    }
}
static void cursor_draw(const struct desktop *d){
    unsigned x=(unsigned)d->mx,y=(unsigned)d->my;
    cursor.area=(struct desktop_rect){x,y,(unsigned)min(CURSOR_W,d->w-d->mx),
                                    (unsigned)min(CURSOR_H,d->h-d->my)};
    cursor.w=(unsigned)d->w;cursor.h=(unsigned)d->h;cursor.valid=1;
    for(unsigned j=0;j<cursor.area.h;j++)for(unsigned i=0;i<cursor.area.w;i++){
        unsigned at=(y+j)*cursor.w+x+i;
        cursor.saved[j*CURSOR_W+i]=canvas[at];
        if(i<=(unsigned)min((int)j/2,8))
            canvas[at]=(i==0||i==(unsigned)min((int)j/2,8)||j==17)?0x080a0e:0xf8fafc;
    }
}
const uint32_t *desktop_cursor_update(const struct desktop *d,struct desktop_rect dirty[2]){
    if(!d||!dirty||!cursor.valid||cursor.w!=(unsigned)d->w||cursor.h!=(unsigned)d->h||
       d->mx<0||d->my<0||d->mx>=d->w||d->my>=d->h)return 0;
    dirty[0]=cursor.area;
    for(unsigned j=0;j<cursor.area.h;j++)for(unsigned i=0;i<cursor.area.w;i++)
        canvas[(cursor.area.y+j)*cursor.w+cursor.area.x+i]=cursor.saved[j*CURSOR_W+i];
    cursor_draw(d);dirty[1]=cursor.area;
    return canvas;
}
const uint32_t *desktop_render(const struct desktop *d){
    if(!d||d->w<640||d->w>DESKTOP_W||d->h<400||d->h>DESKTOP_H)return 0;
    cursor.valid=0;
    wallpaper(d);
    uint32_t a=accents[d->wallpaper];
    rect(d,0,0,d->w,36,0x131820);rect(d,0,35,d->w,1,0x404956);
    rect(d,16,11,6,15,a);label(d,29,11,"NINJA-OS",2,0xf5f6f9);
    label(d,151,15,"WORKSPACE",1,0x9facc0);
    rect(d,d->w-135,5,127,26,0x28313e);label(d,d->w-124,15,"F4 CONSOLE",1,0xe3e9f1);
    rect(d,0,36,86,d->h-36,0x141a23);rect(d,85,36,1,d->h-36,0x394451);
    for(int i=0;i<3;i++){
        int y=54+i*76;
        rect(d,8,y,70,65,d->active==i?0x303a49:0x202833);
        if(d->windows[i].open)rect(d,8,y,3,65,a);
        icon(d,i,31,y+9,d->active==i?a:0xc0cede);
        label(d,13,y+37,titles[i],1,0xe1e8f0);
        label(d,37,y+51,shortcuts[i],1,0x94a4b9);
    }
    rect(d,86,d->h-28,d->w-86,28,0x141a23);
    label(d,102,d->h-18,"NINJA-OS 0.14.1",1,0xb9c6d8);
    label(d,d->w-160,d->h-18,"F5 CLOSE / ESC CONSOLE",1,0xb9c6d8);
    for(int i=0;i<3;i++)if(d->windows[d->z[i]].open)draw_window(d,d->z[i]);
    cursor_draw(d);
    return canvas;
}
enum desktop_event desktop_key(struct desktop *d,int key){
    if(key==27||key==DESKTOP_KEY_F4)return DESKTOP_QUIT;
    if(key==DESKTOP_KEY_F5&&d->active>=0){close_window(d,d->active);return DESKTOP_CLOSED;}
    if(key>=DESKTOP_KEY_F1&&key<=DESKTOP_KEY_F3)return open_window(d,key-DESKTOP_KEY_F1);
    if(key==9){int id=(d->active+1)%3;return open_window(d,id);}
    if(d->active>=0&&key>=DESKTOP_KEY_UP&&key<=DESKTOP_KEY_RIGHT){
        struct desktop_window *v=&d->windows[d->active];
        move_window(d,d->active,v->x+(key==DESKTOP_KEY_RIGHT?16:key==DESKTOP_KEY_LEFT?-16:0),
                    v->y+(key==DESKTOP_KEY_DOWN?16:key==DESKTOP_KEY_UP?-16:0));return DESKTOP_MOVED;
    }
    if(d->active==2&&key>='1'&&key<='3'){d->wallpaper=key-'1';return DESKTOP_WALLPAPER;}
    if(d->active==2&&key>='4'&&key<='6'){d->pointer_speed=key-'3';return DESKTOP_SPEED;}
    if(d->active==1){
        if(key=='\b'&&d->note_len){d->notes[--d->note_len]=0;return DESKTOP_REDRAW;}
        if((key=='\n'||(key>=32&&key<127))&&d->note_len<sizeof(d->notes)-1){
            d->notes[d->note_len++]=(char)key;d->notes[d->note_len]=0;return DESKTOP_REDRAW;
        }
    }
    return DESKTOP_NONE;
}
enum desktop_event desktop_mouse(struct desktop *d,int dx,int dy,unsigned buttons){
    int ox=d->mx,oy=d->my,speed=clamp(d->pointer_speed,1,3);
    d->mx=clamp(d->mx+clamp(dx,-1024,1024)*speed,0,d->w-1);
    d->my=clamp(d->my+clamp(dy,-768,768)*speed,0,d->h-1);
    int moved=ox!=d->mx||oy!=d->my;
    int pressed=(buttons&1)&&!(d->buttons&1);
    d->buttons=(int)buttons;
    if(!(buttons&1))d->drag=-1;
    if(d->drag>=0){
        struct desktop_window *v=&d->windows[d->drag];
        int x=v->x,y=v->y;
        move_window(d,d->drag,d->mx-d->dx,d->my-d->dy);
        if(x!=v->x||y!=v->y)return DESKTOP_MOVED;
        return moved?DESKTOP_CURSOR:DESKTOP_NONE;
    }
    if(pressed){
        for(int i=2;i>=0;i--){
            int id=d->z[i];struct desktop_window *v=&d->windows[id];
            if(!v->open||!hit(d->mx,d->my,v->x,v->y,v->w,v->h))continue;
            focus(d,id);
            if(hit(d->mx,d->my,v->x+v->w-34,v->y+6,25,24)){close_window(d,id);return DESKTOP_CLOSED;}
            if(d->my<v->y+36){d->drag=id;d->dx=d->mx-v->x;d->dy=d->my-v->y;return DESKTOP_REDRAW;}
            if(id==2){
                int cell=(v->w-64)/3;
                for(int k=0;k<3;k++)if(hit(d->mx,d->my,v->x+18+k*(cell+13),v->y+77,cell,72)){
                    d->wallpaper=k;return DESKTOP_WALLPAPER;
                }
                for(int k=0;k<3;k++)if(hit(d->mx,d->my,v->x+18+k*(cell+13),v->y+190,cell,27)){
                    d->pointer_speed=k+1;return DESKTOP_SPEED;
                }
            }
            return DESKTOP_REDRAW;
        }
        if(hit(d->mx,d->my,d->w-135,5,127,26))return DESKTOP_QUIT;
        for(int i=0;i<3;i++)if(hit(d->mx,d->my,8,54+i*76,70,65))return open_window(d,i);
    }
    return moved?DESKTOP_CURSOR:DESKTOP_NONE;
}
