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
static const char *titles[DESKTOP_APPS]={"SYSTEM","NOTES","APPEARANCE","APP MANAGER","STORAGE"};
static const char *shortcuts[DESKTOP_APPS]={"F1","F2","F3","F7","F8"};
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
    int at=0;while(at<DESKTOP_APPS-1&&d->z[at]!=id)at++;
    for(int i=at;i<DESKTOP_APPS-1;i++)d->z[i]=d->z[i+1];
    d->z[DESKTOP_APPS-1]=id;d->active=id;
}
static enum desktop_event open_window(struct desktop *d,int id){
    d->windows[id].open=1;focus(d,id);
    d->menu=0;
    return id==4?DESKTOP_STORAGE_OPEN:id==3?DESKTOP_APPS_OPEN:(enum desktop_event)(DESKTOP_SYSTEM+id);
}
static void close_window(struct desktop *d,int id){
    d->windows[id].open=0;d->active=-1;d->drag=-1;
    for(int i=DESKTOP_APPS-1;i>=0;i--)if(d->windows[d->z[i]].open){d->active=d->z[i];break;}
}
static void move_window(struct desktop *d,int id,int x,int y){
    struct desktop_window *v=&d->windows[id];
    v->x=clamp(x,94,d->w-v->w-8);
    v->y=clamp(y,42,d->h-v->h-44);
}
int desktop_init(struct desktop *d,unsigned w,unsigned h,unsigned mem,unsigned pci,const char *vendor){
    if(!d||w<640||h<400)return 0;
    if(w>DESKTOP_W){h=(uint64_t)h*DESKTOP_W/w;w=DESKTOP_W;}
    if(h>DESKTOP_H){w=(uint64_t)w*DESKTOP_H/h;h=DESKTOP_H;}
    if(w<640||h<400)return 0;
    *d=(struct desktop){0};d->w=(int)w;d->h=(int)h;d->mx=d->w/2;d->my=d->h/2;
    d->free_mib=mem;d->pci_devices=pci;d->active=-1;d->drag=-1;d->pointer_speed=2;d->app_selected=-1;
    cursor.valid=0;
    for(unsigned i=0;i<12&&vendor&&vendor[i];i++)d->vendor[i]=vendor[i];
    for(int i=0;i<DESKTOP_APPS;i++){
        d->z[i]=i;d->windows[i].w=min(526,d->w-126);
        d->windows[i].h=min(i==1?342:284,d->h-100);
        move_window(d,i,118+i*44,65+i*38);
    }
    return 1;
}
int desktop_set_clock(struct desktop *d,int valid,const struct rtc_time *t){
    int h=valid?t->hour:0,m=valid?t->minute:0;
    if(d->clock_valid==valid&&d->clock_hour==h&&d->clock_minute==m)return 0;
    d->clock_valid=valid;d->clock_hour=h;d->clock_minute=m;return 1;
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
    if(id==4){rect(d,x,y+3,24,20,color);rect(d,x+2,y+5,20,12,0x1c222c);rect(d,x+5,y+19,3,2,0x1c222c);}
    if(id==3){for(int k=0;k<4;k++)rect(d,x+(k%2)*13,y+(k/2)*13,10,10,color);}
    if(id==2){rect(d,x,y+2,24,20,color);rect(d,x+2,y+4,20,16,0x1c222c);rect(d,x+5,y+7,5,5,color);rect(d,x+11,y+13,8,4,color);}
}
static void button(const struct desktop *d,int x,int y,int w,int h,const char *s){
    rect(d,x,y,w,h,0x354252);label(d,x+7,y+(h-7)/2,s,1,0xe8edf5);
}
static enum desktop_event install_demo(struct desktop *d){
    int slot=app_install_demo(d->apps);
    if(slot<0)return DESKTOP_APP_REFUSED;
    d->app_selected=slot;return DESKTOP_APP_INSTALLED;
}
static enum desktop_event launch_app(struct desktop *d,int slot){
    if(!d->apps||slot<0||slot>=APP_LIMIT||!d->apps->entries[slot].kind)return DESKTOP_APP_REFUSED;
    d->app_selected=slot;d->app_view=1;return DESKTOP_APP_OPEN;
}
static enum desktop_event remove_app(struct desktop *d){
    if(d->app_selected<0||!app_remove(d->apps,(unsigned)d->app_selected))return DESKTOP_APP_REFUSED;
    d->app_selected=-1;d->app_view=0;return DESKTOP_APP_REMOVED;
}
static void draw_apps(const struct desktop *d,int x,int y,int w,int h){
    label(d,x+18,y+47,"SESSION PACKAGES - RAM ONLY",1,0xb7c3d5);
    const struct ninja_app *app=0;
    if(d->apps&&d->app_selected>=0&&d->app_selected<APP_LIMIT)app=&d->apps->entries[d->app_selected];
    if(d->app_view&&app&&app->kind){
        button(d,x+18,y+65,80,24,"B - BACK");
        label(d,x+18,y+103,app->title,2,0xf1f4f9);
        int cols=(w-36)/6;
        for(int i=0;app->body[i]&&i<APP_BODY_MAX;i++){
            char ch[2]={app->body[i],0};label(d,x+18+(i%cols)*6,y+132+(i/cols)*10,ch,1,0xc0cede);
        }
        if(app->kind==APP_COUNTER){
            number(d,x+18,y+h-66,app->count,2,0xf1f4f9);
            button(d,x+18,y+h-38,144,26,"SPACE - INCREMENT");
        }
    }else{
        button(d,x+18,y+64,138,25,"I - INSTALL DEMO");
        button(d,x+w-145,y+64,127,25,"R - REMOVE");
        for(int i=0;i<APP_LIMIT;i++){
            int row=y+98+i*30;
            rect(d,x+18,row,w-36,26,d->app_selected==i?0x354252:0x252e3b);
            number(d,x+27,row+9,(unsigned)i+1,1,0xb7c3d5);
            label(d,x+45,row+9,d->apps&&d->apps->entries[i].kind?d->apps->entries[i].title:"EMPTY SLOT",1,0xe8edf5);
        }
        label(d,x+18,y+h-30,"CLICK OR 1-4 TO OPEN; B TO RETURN",1,0xaebacb);
        label(d,x+18,y+h-16,"IMPORT: CONSOLE APPADD DISK PART PATH.NAP",1,0xaebacb);
    }
}
static unsigned storage_visible(const struct desktop *d){return (unsigned)(d->windows[4].h-136)/24;}
static void storage_scroll(struct desktop *d,int delta){
    struct storage_view *s=d->storage;
    if(!s||!s->count||s->mode==ST_PREVIEW)return;
    s->selected=(unsigned)clamp((int)s->selected+delta,0,(int)s->count-1);
    unsigned visible=storage_visible(d);
    if(s->selected<s->offset)s->offset=s->selected;
    if(s->selected>=s->offset+visible)s->offset=s->selected-visible+1;
}
static void draw_storage(const struct desktop *d,int x,int y,int w,int h){
    const struct storage_view *v=d->storage;
    if(!v)return;
    label(d,x+18,y+47,v->title,1,0xe8edf5);
    button(d,x+18,y+64,70,23,"B - BACK");
    button(d,x+96,y+64,110,23,"R - SATA SCAN");
    button(d,x+214,y+64,110,23,"U - USB SCAN");
    if(v->mode==ST_PREVIEW){
        rect(d,x+18,y+98,w-36,h-137,0x10151d);
        unsigned cols=(unsigned)(w-48)/6,lines=(unsigned)(h-150)/10,c=0,r=0;
        for(unsigned i=0;i<v->preview_len&&r<lines;i++){
            uint8_t ch=v->preview[i];
            if(ch=='\r')continue;
            if(ch=='\n'){c=0;r++;continue;}
            if(c==cols){c=0;r++;}
            if(r>=lines)break;
            char str[2]={ch>=32&&ch<127?(char)ch:'.',0};
            label(d,x+24+(int)c*6,y+105+(int)r*10,str,1,0xe8edf5);c++;
        }
    }else{
        unsigned n=storage_visible(d);
        for(unsigned i=0;i<n&&v->offset+i<v->count;i++){
            unsigned j=v->offset+i;const struct storage_row *r=&v->rows[j];
            int row=y+98+(int)i*24;
            rect(d,x+18,row,w-36,22,j==v->selected?0x354252:0x252e3b);
            if(r->directory)rect(d,x+26,row+7,12,9,0xe4b35c);
            else rect(d,x+26,row+5,9,12,0xb6c7db);
            label(d,x+48,row+8,r->name,1,0xf1f4f9);
            if(r->bytes&&v->mode!=ST_FILES){number(d,x+w-104,row+8,(unsigned)(r->bytes/1048576),1,0xb7c3d5);label(d,x+w-42,row+8,"MB",1,0xb7c3d5);}
        }
        number(d,x+18,y+h-35,v->count,1,0xaebacb);label(d,x+56,y+h-35,"ITEMS / UP DOWN ENTER",1,0xaebacb);
    }
    label(d,x+18,y+h-20,v->message,1,0xaebacb);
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
        label(d,x+20,y+52,"NINJA-OS / 0.16",2,a);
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
    }else if(id==2){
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
    }else if(id==3)draw_apps(d,x,y,w,h);else draw_storage(d,x,y,w,h);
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
    for(int i=0;i<DESKTOP_APPS;i++){
        int y=46+i*62;
        rect(d,8,y,70,57,d->active==i?0x303a49:0x202833);
        if(d->windows[i].open)rect(d,8,y,3,57,a);
        icon(d,i,31,y+4,d->active==i?a:0xc0cede);
        label(d,13,y+31,titles[i],1,0xe1e8f0);
        label(d,37,y+44,shortcuts[i],1,0x94a4b9);
    }
    for(int i=0;i<DESKTOP_APPS;i++)if(d->windows[d->z[i]].open)draw_window(d,d->z[i]);
    int bar=d->h-36;
    rect(d,0,bar,d->w,36,0x131820);rect(d,0,bar,d->w,1,0x404956);
    rect(d,8,bar+5,86,26,d->menu?a:0x354252);
    label(d,15,bar+10,"START",2,0xf1f4f9);label(d,78,bar+15,"F6",1,0xe3e9f2);
    for(int i=0;i<DESKTOP_APPS;i++)if(d->windows[i].open){
        int x=102+i*86;
        rect(d,x,bar+5,82,26,i==d->active?0x354252:0x202833);
        if(i==d->active)rect(d,x,bar+29,82,2,a);
        label(d,x+7,bar+15,titles[i],1,0xe3e9f2);
    }
    char time[6]="--:--";
    if(d->clock_valid){
        time[0]=(char)('0'+d->clock_hour/10);time[1]=(char)('0'+d->clock_hour%10);
        time[3]=(char)('0'+d->clock_minute/10);time[4]=(char)('0'+d->clock_minute%10);
    }
    label(d,d->w-86,bar+6,"CLOCK",1,0x9facc0);label(d,d->w-86,bar+17,time,2,0xf1f4f9);
    if(d->menu){
        int top=bar-192;
        rect(d,8,top,224,192,0x38424e);rect(d,9,top+1,222,190,0x202833);
        label(d,20,top+12,"NINJA-OS LAUNCHER",1,a);
        for(int i=0;i<DESKTOP_APPS;i++){
            int y=top+30+i*32;
            button(d,16,y,208,28,titles[i]);
            number(d,208,y+10,(unsigned)i+1,1,0xaebacb);
        }
    }
    cursor_draw(d);
    return canvas;
}
enum desktop_event desktop_key(struct desktop *d,int key){
    if(key==DESKTOP_KEY_F6){d->menu=!d->menu;return DESKTOP_START;}
    if(d->menu){
        if(key==27){d->menu=0;return DESKTOP_START;}
        if(key>='1'&&key<='5')return open_window(d,key-'1');
        if(key!=DESKTOP_KEY_F4)return DESKTOP_NONE;
    }
    if(key==DESKTOP_KEY_F7)return open_window(d,3);
    if(key==DESKTOP_KEY_F8)return open_window(d,4);
    if(key==27||key==DESKTOP_KEY_F4)return DESKTOP_QUIT;
    if(key==DESKTOP_KEY_F5&&d->active>=0){close_window(d,d->active);return DESKTOP_CLOSED;}
    if(key>=DESKTOP_KEY_F1&&key<=DESKTOP_KEY_F3)return open_window(d,key-DESKTOP_KEY_F1);
    if(key==9){int id=(d->active+1)%DESKTOP_APPS;return open_window(d,id);}
    if(d->active==4&&d->storage){
        if(key=='r'||key=='R')return DESKTOP_STORAGE_SCAN;
        if(key=='u'||key=='U')return DESKTOP_STORAGE_USB;
        if(key=='b'||key=='B'||key=='\b')return DESKTOP_STORAGE_BACK;
        if(key=='\n')return DESKTOP_STORAGE_ENTRY;
        if(key==DESKTOP_KEY_UP||key==DESKTOP_KEY_DOWN){storage_scroll(d,key==DESKTOP_KEY_UP?-1:1);return DESKTOP_REDRAW;}
    }
    if(d->active>=0&&key>=DESKTOP_KEY_UP&&key<=DESKTOP_KEY_RIGHT){
        struct desktop_window *v=&d->windows[d->active];
        move_window(d,d->active,v->x+(key==DESKTOP_KEY_RIGHT?16:key==DESKTOP_KEY_LEFT?-16:0),
                    v->y+(key==DESKTOP_KEY_DOWN?16:key==DESKTOP_KEY_UP?-16:0));return DESKTOP_MOVED;
    }
    if(d->active==2&&key>='1'&&key<='3'){d->wallpaper=key-'1';return DESKTOP_WALLPAPER;}
    if(d->active==2&&key>='4'&&key<='6'){d->pointer_speed=key-'3';return DESKTOP_SPEED;}
    if(d->active==3){
        if(d->app_view){
            if(key=='b'||key=='B'){d->app_view=0;return DESKTOP_REDRAW;}
            if(key==' '&&app_increment(d->apps,(unsigned)d->app_selected))return DESKTOP_APP_INCREMENT;
        }else{
            if(key=='i'||key=='I')return install_demo(d);
            if(key=='r'||key=='R')return remove_app(d);
            if(key>='1'&&key<='4')return launch_app(d,key-'1');
        }
    }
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
        int bar=d->h-36;
        if(hit(d->mx,d->my,8,bar+5,86,26)){d->menu=!d->menu;return DESKTOP_START;}
        if(d->menu){
            for(int i=0;i<DESKTOP_APPS;i++)if(hit(d->mx,d->my,16,bar-162+i*32,208,28))return open_window(d,i);
            d->menu=0;return DESKTOP_START;
        }
        if(d->my>=bar){
            for(int i=0;i<DESKTOP_APPS;i++)if(d->windows[i].open&&hit(d->mx,d->my,102+i*86,bar+5,82,26))return open_window(d,i);
            return moved?DESKTOP_CURSOR:DESKTOP_NONE;
        }
        for(int i=DESKTOP_APPS-1;i>=0;i--){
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
            if(id==4&&d->storage){
                if(hit(d->mx,d->my,v->x+18,v->y+64,70,23))return DESKTOP_STORAGE_BACK;
                if(hit(d->mx,d->my,v->x+96,v->y+64,110,23))return DESKTOP_STORAGE_SCAN;
                if(hit(d->mx,d->my,v->x+214,v->y+64,110,23))return DESKTOP_STORAGE_USB;
                if(d->storage->mode!=ST_PREVIEW)
                    for(unsigned k=0;k<storage_visible(d)&&d->storage->offset+k<d->storage->count;k++)
                        if(hit(d->mx,d->my,v->x+18,v->y+98+(int)k*24,v->w-36,22)){
                            d->storage->selected=d->storage->offset+k;return DESKTOP_STORAGE_ENTRY;
                        }
            }
            if(id==3){
                if(d->app_view){
                    if(hit(d->mx,d->my,v->x+18,v->y+65,80,24)){d->app_view=0;return DESKTOP_REDRAW;}
                    if(hit(d->mx,d->my,v->x+18,v->y+v->h-38,144,26)&&app_increment(d->apps,(unsigned)d->app_selected))
                        return DESKTOP_APP_INCREMENT;
                }else{
                    if(hit(d->mx,d->my,v->x+18,v->y+64,138,25))return install_demo(d);
                    if(hit(d->mx,d->my,v->x+v->w-145,v->y+64,127,25))return remove_app(d);
                    for(int k=0;k<APP_LIMIT;k++)if(hit(d->mx,d->my,v->x+18,v->y+98+k*30,v->w-36,26))return launch_app(d,k);
                }
            }
            return DESKTOP_REDRAW;
        }
        if(hit(d->mx,d->my,d->w-135,5,127,26))return DESKTOP_QUIT;
        for(int i=0;i<DESKTOP_APPS;i++)if(hit(d->mx,d->my,8,46+i*62,70,57))return open_window(d,i);
    }
    return moved?DESKTOP_CURSOR:DESKTOP_NONE;
}
