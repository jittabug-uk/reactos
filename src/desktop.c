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
static const char *titles[DESKTOP_APPS]={"SYSTEM","NOTES","APPEARANCE","APP MANAGER","STORAGE","WEB BROWSER"};
static const char *shortcuts[DESKTOP_APPS]={"F1","F2","F3","F7","F8","F12"};
/* Independent classic shell palette: soft parchment, graphite and Ninja crimson.
 * The launcher/taskbar/window roles are separate from native storage and apps. */
#define FACE 0xd8d4ce
#define FIELD 0xf8f5ef
#define INK 0x24252b
#define MUTED 0x57565d
#define EDGE 0x77747a
#define HI 0xfffcf7
#define SELECT 0x863748
#define WHITE 0xfffaf6
#define MENU_H 259
static const char *icon_names[DESKTOP_APPS]={"SYSTEM","NOTES","SETTINGS","APPS","STORAGE","WEB"};
static const uint32_t icon_colors[DESKTOP_APPS]={0x91bacb,0xffdeb0,0xc9abea,0xe8b95d,0xc6cbd2,0x86c9b0};
static const uint32_t title_colors[3]={0x762b3d,0x355c77,0x694276};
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
static void hex(const struct desktop *d,int x,int y,unsigned v,int digits,uint32_t color){
    char buf[9];
    for(int i=digits-1;i>=0;i--){buf[i]="0123456789ABCDEF"[v&15];v>>=4;}
    buf[digits]=0;label(d,x,y,buf,1,color);
}
static int hit(int x,int y,int l,int t,int w,int h){return x>=l&&y>=t&&x-l<w&&y-t<h;}
static void focus(struct desktop *d,int id){
    d->hidden_mask=0;
    int at=0;while(at<DESKTOP_APPS-1&&d->z[at]!=id)at++;
    for(int i=at;i<DESKTOP_APPS-1;i++)d->z[i]=d->z[i+1];
    d->z[DESKTOP_APPS-1]=id;d->active=id;d->windows[id].minimized=0;
}
static enum desktop_event open_window(struct desktop *d,int id){
    d->windows[id].open=1;focus(d,id);
    desktop_wifi_password_clear(d);d->menu=0;d->wifi.open=0;
    return id==DESKTOP_BROWSER?DESKTOP_BROWSER_OPEN:id==4?DESKTOP_STORAGE_OPEN:id==3?DESKTOP_APPS_OPEN:(enum desktop_event)(DESKTOP_SYSTEM+id);
}
static int visible(const struct desktop_window *v){return v->open&&!v->minimized;}
static void pick_active(struct desktop *d){
    d->active=-1;d->drag=-1;
    for(int i=DESKTOP_APPS-1;i>=0;i--)if(visible(&d->windows[d->z[i]])){d->active=d->z[i];break;}
}
static void close_window(struct desktop *d,int id){
    struct desktop_window *v=&d->windows[id];
    v->open=0;v->minimized=0;
    if(v->maximized){v->x=v->rx;v->y=v->ry;v->w=v->rw;v->h=v->rh;v->maximized=0;}
    pick_active(d);
}
static enum desktop_event show_desktop(struct desktop *d){
    desktop_wifi_password_clear(d);d->menu=0;d->wifi.open=0;
    if(d->hidden_mask){
        for(int i=0;i<DESKTOP_APPS;i++)if(d->hidden_mask&(1u<<i))d->windows[i].minimized=0;
        d->hidden_mask=0;pick_active(d);return DESKTOP_RESTORE_DESKTOP;
    }
    for(int i=0;i<DESKTOP_APPS;i++)if(visible(&d->windows[i])){
        d->hidden_mask|=1u<<i;d->windows[i].minimized=1;
    }
    pick_active(d);return DESKTOP_SHOW_DESKTOP;
}
static unsigned device_rows(const struct desktop *d){return (unsigned)(d->windows[0].h-116)/20;}
static void device_scroll(struct desktop *d,int delta){
    unsigned rows=device_rows(d);
    unsigned limit=d->pci_count>rows?d->pci_count-rows:0;
    d->pci_offset=(unsigned)clamp((int)d->pci_offset+delta,0,(int)limit);
}
static enum desktop_event minimize_window(struct desktop *d,int id){
    d->windows[id].minimized=1;
    pick_active(d);
    return DESKTOP_MINIMIZED;
}
static void storage_scroll(struct desktop *d,int delta);
static enum desktop_event toggle_maximize(struct desktop *d,int id){
    struct desktop_window *v=&d->windows[id];
    d->drag=-1;
    if(v->maximized){
        v->x=v->rx;v->y=v->ry;v->w=v->rw;v->h=v->rh;v->maximized=0;
        if(id==4)storage_scroll(d,0);
        if(id==DESKTOP_BROWSER)d->browser.scroll=0;
        if(id==0)device_scroll(d,0);
        return DESKTOP_RESTORED;
    }
    v->rx=v->x;v->ry=v->y;v->rw=v->w;v->rh=v->h;
    v->x=4;v->y=4;v->w=d->w-8;v->h=d->h-44;v->maximized=1;
    if(id==4)storage_scroll(d,0);
        if(id==DESKTOP_BROWSER)d->browser.scroll=0;
    if(id==0)device_scroll(d,0);
    return DESKTOP_MAXIMIZED;
}
static enum desktop_event task_click(struct desktop *d,int id){
    if(id==d->active&&visible(&d->windows[id]))return minimize_window(d,id);
    int was_minimized=d->windows[id].minimized;
    focus(d,id);
    return was_minimized?DESKTOP_RESTORED:open_window(d,id);
}
static void move_window(struct desktop *d,int id,int x,int y){
    struct desktop_window *v=&d->windows[id];
    if(v->maximized)return;
    v->x=clamp(x,8,d->w-v->w-8);
    v->y=clamp(y,8,d->h-v->h-44);
}
/* UI zoom is relative to the normal logical canvas. Never reprogram
 * the display hardware, and never shrink below the supported layout. */
static int scaled_size(unsigned fw,unsigned fh,unsigned scale,int *width,int *height){
    if(fw<640||fh<400||(scale!=100&&scale!=125&&scale!=150))return 0;
    if(fw>DESKTOP_W){fh=(uint64_t)fh*DESKTOP_W/fw;fw=DESKTOP_W;}
    if(fh>DESKTOP_H){fw=(uint64_t)fw*DESKTOP_H/fh;fh=DESKTOP_H;}
    fw=fw*100/scale;fh=fh*100/scale;
    if(fw<640||fh<400)return 0;
    *width=(int)fw;*height=(int)fh;return 1;
}
static void normal_geometry(struct desktop *d,int id,int *x,int *y,int *w,int *h){
    *w=min(526,d->w-126);*h=min(id==DESKTOP_BROWSER?410:id==1?342:284,d->h-100);
    *x=clamp(*x,8,d->w-*w-8);
    *y=clamp(*y,8,d->h-*h-44);
}
static enum desktop_event change_scale(struct desktop *d,unsigned scale){
    int w,h;
    if(!scaled_size(d->fb_w,d->fb_h,scale,&w,&h))return DESKTOP_SCALE_REFUSED;
    if(scale==d->ui_scale)return DESKTOP_REDRAW;
    d->mx=clamp(d->mx*w/d->w,0,w-1);
    d->my=clamp(d->my*h/d->h,0,h-1);
    d->w=w;d->h=h;d->ui_scale=scale;d->drag=-1;cursor.valid=0;
    for(int id=0;id<DESKTOP_APPS;id++){
        struct desktop_window *v=&d->windows[id];
        if(v->maximized){
            normal_geometry(d,id,&v->rx,&v->ry,&v->rw,&v->rh);
            v->x=4;v->y=4;v->w=w-8;v->h=h-44;
        }else normal_geometry(d,id,&v->x,&v->y,&v->w,&v->h);
    }
    device_scroll(d,0);storage_scroll(d,0);d->browser.scroll=0;
    return DESKTOP_SCALE_CHANGED;
}
int desktop_init(struct desktop *d,unsigned fw,unsigned fh,unsigned mem,unsigned pci,const char *vendor){
    int w,h;
    if(!d||!scaled_size(fw,fh,100,&w,&h))return 0;
    *d=(struct desktop){0};d->w=w;d->h=h;d->mx=w/2;d->my=h/2;
    d->fb_w=fw;d->fb_h=fh;d->ui_scale=100;d->free_mib=mem;d->pci_devices=pci;d->active=-1;d->drag=-1;d->pointer_speed=2;d->app_selected=-1;
    cursor.valid=0;
    for(unsigned i=0;i<12&&vendor&&vendor[i];i++)d->vendor[i]=vendor[i];
    for(int i=0;i<DESKTOP_APPS;i++){
        d->z[i]=i;d->windows[i].w=min(526,d->w-126);
        d->windows[i].h=min(i==DESKTOP_BROWSER?410:i==1?342:284,d->h-100);
        move_window(d,i,max(94,min(118+i*44,d->w-d->windows[i].w-8)),
                    max(42,min(65+i*38,d->h-d->windows[i].h-44)));
    }
    return 1;
}
/* Relative signal indication only, not dBm or a promised link quality. */
unsigned desktop_wifi_signal_bars(uint8_t raw){
    if(!ar9287_rssi_known(raw))return 0;
    return raw>=40?4:raw>=25?3:raw>=12?2:1;
}
static int wifi_ap_before(const struct ar9287_ap *a,const struct ar9287_ap *b){
    int av=ar9287_rssi_known(a->rssi),bv=ar9287_rssi_known(b->rssi);
    if(av!=bv)return av>bv;
    if(av&&a->rssi!=b->rssi)return a->rssi>b->rssi;
    if(a->channel!=b->channel)return a->channel<b->channel;
    for(unsigned i=0;i<6;i++)if(a->bssid[i]!=b->bssid[i])return a->bssid[i]<b->bssid[i];
    return 0;
}
static int wifi_same_ap(const struct ar9287_ap *a,const struct ar9287_ap *b){
    if(a->channel!=b->channel)return 0;
    for(unsigned i=0;i<6;i++)if(a->bssid[i]!=b->bssid[i])return 0;
    return 1;
}
/* Volatile stores deliberately survive optimization. No credential
 * is copied to a driver, browser, serial log, disk or saved catalog. */
static void wifi_password_erase(struct desktop_wifi_password *p){
    volatile uint8_t *bytes=p->bytes;
    for(unsigned i=0;i<DESKTOP_WIFI_PASSWORD_MAX;i++)bytes[i]=0;
    p->length=0;
}
void desktop_wifi_password_clear(struct desktop *d){
    if(!d)return;
    wifi_password_erase(&d->wifi.password);
    d->wifi.password.state=WIFI_PASSWORD_CLOSED;
}
static const struct ar9287_ap *wifi_selected_ap(const struct desktop *d){
    int at=d->wifi.selected;
    if(d->wifi.disabled||d->wifi.state!=DESKTOP_WIFI_RESULTS||at<0||
       (unsigned)at>=d->wifi.results.count||(unsigned)at>=AR9287_AP_MAX)return 0;
    return &d->wifi.results.aps[at];
}
/* An RSN advertisement is NOT evidence of a supported PSK AKM.
 * Limit the format-only preview to named RSN-protected APs. */
static int wifi_password_eligible(const struct desktop *d){
    const struct ar9287_ap *a=wifi_selected_ap(d);
    if(!a||!a->ssid_len||a->ssid_len>AR9287_SSID_MAX||
       (a->security&(AR9287_PRIVACY|AR9287_RSN))!=(AR9287_PRIVACY|AR9287_RSN))return 0;
    unsigned any=0;for(unsigned i=0;i<a->ssid_len;i++)any|=a->ssid[i];
    return any!=0;
}
static enum desktop_event wifi_password_open(struct desktop *d){
    if(!d->wifi.open||!wifi_password_eligible(d))return DESKTOP_NONE;
    desktop_wifi_password_clear(d);
    d->wifi.password.state=WIFI_PASSWORD_EDIT;
    d->drag=-1;return DESKTOP_REDRAW;
}
static int wifi_hex(uint8_t c){return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');}
static enum desktop_event wifi_password_check(struct desktop *d){
    struct desktop_wifi_password *p=&d->wifi.password;
    if(!d->wifi.open||!wifi_password_eligible(d)){
        desktop_wifi_password_clear(d);return DESKTOP_REDRAW;
    }
    enum desktop_wifi_password_state next=WIFI_PASSWORD_FORMAT_OK;
    /* 8..63 printable ASCII or exactly 64 hexadecimal digits.
     * A successful check does NOT derive a key or authenticate. */
    if(p->state==WIFI_PASSWORD_OVERFLOW||p->length>DESKTOP_WIFI_PASSWORD_MAX)next=WIFI_PASSWORD_OVERFLOW;
    else if(p->length<8)next=WIFI_PASSWORD_LENGTH;
    else for(unsigned i=0;i<p->length;i++){
        if(p->length==64&&!wifi_hex(p->bytes[i])){next=WIFI_PASSWORD_HEX;break;}
        if(p->bytes[i]<32||p->bytes[i]>126){next=WIFI_PASSWORD_LENGTH;break;}
    }
    wifi_password_erase(p);p->state=next;
    return DESKTOP_REDRAW;
}
static enum desktop_event wifi_password_key(struct desktop *d,int key){
    struct desktop_wifi_password *p=&d->wifi.password;
    if(!d->wifi.open||!wifi_password_eligible(d)||key==27||
       key==DESKTOP_KEY_F4||key==DESKTOP_KEY_F5||key==DESKTOP_KEY_F6||key==DESKTOP_KEY_F11){
        desktop_wifi_password_clear(d);return DESKTOP_REDRAW;
    }
    if(key=='\n')return wifi_password_check(d);
    if(key=='\b'){
        if(p->length&&p->length<=DESKTOP_WIFI_PASSWORD_MAX){
            volatile uint8_t *bytes=p->bytes;bytes[--p->length]=0;
        }
        p->state=WIFI_PASSWORD_EDIT;return DESKTOP_REDRAW;
    }
    if(key>=32&&key<=126){
        if(p->length>=DESKTOP_WIFI_PASSWORD_MAX){p->state=WIFI_PASSWORD_OVERFLOW;return DESKTOP_REDRAW;}
        p->bytes[p->length++]=(uint8_t)key;p->state=WIFI_PASSWORD_EDIT;
        return DESKTOP_REDRAW;
    }
    /* Modal: no control character, hotkey or credential reaches another app. */
    return DESKTOP_NONE;
}
/* UI copies validated bounded snapshots; stale lists are cleared when
 * no verified results exist, including failed and pending scans. */
int desktop_set_wifi_disabled(struct desktop *d,int disabled){
    if(!d||d->wifi.disabled==!!disabled)return 0;
    desktop_wifi_password_clear(d);
    d->wifi.disabled=!!disabled;return 1;
}
int desktop_set_wifi_radio(struct desktop *d,enum ar9287_radio_state state){
    if(!d||(unsigned)state>AR_RADIO_ON||d->wifi.radio==state)return 0;
    d->wifi.radio=state;return 1;
}
int desktop_set_wifi(struct desktop *d,enum desktop_wifi_state state,unsigned candidates,
                     const struct ar9287_scan_result *result){
    if(!d)return 0;
    desktop_wifi_password_clear(d);
    if((unsigned)state>DESKTOP_WIFI_FAILED||candidates>13)return 0;
    if(state==DESKTOP_WIFI_RESULTS){
        if(!result||!candidates||result->count>AR9287_AP_MAX||
           result->count>result->accepted||result->saturated>candidates||
           result->accepted>candidates*AR9287_RX_MAX||
           result->dropped>candidates*AR9287_RX_MAX||result->full>candidates*AR9287_RX_MAX)return 0;
        for(unsigned i=0;i<result->count;i++){
            const struct ar9287_ap *a=&result->aps[i];
            unsigned any=0;for(unsigned j=0;j<6;j++)any|=a->bssid[j];
            if(!any||(a->bssid[0]&1)||a->ssid_len>AR9287_SSID_MAX||a->channel<1||a->channel>13||
               (a->security&~(AR9287_PRIVACY|AR9287_RSN|AR9287_WPA))||
               a->wpa2_psk_ccmp>1||
               (a->wpa2_psk_ccmp&&!(a->security&AR9287_RSN))||
               ((a->security&(AR9287_RSN|AR9287_WPA))&&!(a->security&AR9287_PRIVACY)))return 0;
            for(unsigned j=0;j<i;j++)if(wifi_same_ap(a,&result->aps[j]))return 0;
        }
    }
    if(state==DESKTOP_WIFI_ABSENT)d->wifi.radio=AR_RADIO_UNKNOWN;
    d->wifi.state=state;d->wifi.candidates=candidates;d->wifi.offset=0;
    d->wifi.reset=(struct ar9287_reset_trace){0};
    d->wifi.ini=(struct ar9287_ini_trace){0};
    d->wifi.phy=(struct ar9287_phy_trace){0};
    d->wifi.rx=(struct ar9287_rx_trace){0};
    d->wifi.completed=state==DESKTOP_WIFI_RESULTS?candidates:0;d->wifi.channel=0;
    d->wifi.selected=-1;
    if(state==DESKTOP_WIFI_RESULTS){
        d->wifi.results=*result;
        /* Sort only the UI copy, preserving the campaign's hardware order. */
        for(unsigned i=1;i<d->wifi.results.count;i++){
            struct ar9287_ap a=d->wifi.results.aps[i];unsigned j=i;
            while(j&&wifi_ap_before(&a,&d->wifi.results.aps[j-1])){
                d->wifi.results.aps[j]=d->wifi.results.aps[j-1];j--;
            }
            d->wifi.results.aps[j]=a;
        }
        if(d->wifi.results.count)d->wifi.selected=0;
    }else d->wifi.results=(struct ar9287_scan_result){0};
    return 1;
}
int desktop_set_network(struct desktop *d,unsigned state,const uint8_t ip[4]){
    if(state>2)state=0;
    int changed=d->network_state!=state;d->network_state=state;
    for(unsigned i=0;i<4;i++){
        uint8_t v=state==2&&ip?ip[i]:0;
        if(d->network_ip[i]!=v)changed=1;
        d->network_ip[i]=v;
    }
    return changed;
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
    int lx=(d->w-ww)/2,ly=(d->h-36-hh)/2;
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
    if(id==DESKTOP_BROWSER){rect(d,x+1,y+1,22,22,color);rect(d,x+3,y+3,18,18,0x1c222c);rect(d,x+5,y+6,14,2,color);rect(d,x+5,y+11,14,2,color);rect(d,x+5,y+16,14,2,color);rect(d,x+11,y+3,2,18,color);}
    if(id==0){rect(d,x,y,24,16,color);rect(d,x+2,y+2,20,12,0x1c222c);rect(d,x+9,y+16,6,5,color);rect(d,x+4,y+21,16,2,color);}
    if(id==1){rect(d,x+3,y,19,24,color);rect(d,x+6,y+3,13,18,0x1c222c);for(int k=0;k<3;k++)rect(d,x+8,y+6+5*k,9,2,color);}
    if(id==4){rect(d,x,y+3,24,20,color);rect(d,x+2,y+5,20,12,0x1c222c);rect(d,x+5,y+19,3,2,0x1c222c);}
    if(id==3){for(int k=0;k<4;k++)rect(d,x+(k%2)*13,y+(k/2)*13,10,10,color);}
    if(id==2){rect(d,x,y+2,24,20,color);rect(d,x+2,y+4,20,16,0x1c222c);rect(d,x+5,y+7,5,5,color);rect(d,x+11,y+13,8,4,color);}
}
static void button(const struct desktop *d,int x,int y,int w,int h,const char *s){
    rect(d,x,y,w,h,EDGE);rect(d,x+1,y+1,w-2,h-2,FACE);
    rect(d,x+1,y+1,w-2,1,HI);rect(d,x+1,y+1,1,h-2,HI);
    label(d,x+7,y+(h-7)/2,s,1,INK);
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
static enum desktop_event open_app_store(struct desktop *d){
    d->app_view=0;d->app_store_page=1;return DESKTOP_APP_STORE_OPEN;
}
static void draw_app_store(const struct desktop *d,int x,int y){
    label(d,x+18,y+47,"APPLICATION DISK STORAGE (NTFS)",1,INK);
    label(d,x+18,y+101,"DISK",1,MUTED);
    number(d,x+54,y+101,d->app_store_disk,1,INK);
    label(d,x+114,y+101,"PARTITION",1,MUTED);
    number(d,x+180,y+101,d->app_store_part,1,INK);
    label(d,x+18,y+116,d->app_store_model,1,INK);
    if(d->app_store_confirm){
        label(d,x+18,y+140,"REPLACE SAVED CATALOG ON THIS PARTITION?",1,INK);
        label(d,x+18,y+155,"ONLY NINJAAPP.BIN; PREVIOUS VALID SLOT RETAINED.",1,MUTED);
        button(d,x+18,y+178,144,26,"Y - CONFIRM SAVE");
        button(d,x+170,y+178,110,26,"N - CANCEL");
        label(d,x+18,y+217,"CONFIRM WITHIN 120 SECONDS. DO NOT POWER OFF.",1,MUTED);
    }else{
        button(d,x+18,y+64,74,24,"B - BACK");
        button(d,x+100,y+64,126,24,"D - NEXT DISK");
        button(d,x+234,y+64,130,24,"P - NEXT PART");
        button(d,x+18,y+146,158,26,"L - LOAD SESSION");
        button(d,x+184,y+146,158,26,"S - SAVE PREVIEW");
        label(d,x+18,y+184,"LOAD REPLACES ALL SESSION APPS; READ ONLY.",1,MUTED);
        label(d,x+18,y+199,"SAVE NEEDS A PREPARED INACTIVE NTFS PARTITION.",1,MUTED);
        label(d,x+18,y+214,"NO FORMAT OR FILE CREATION FROM THIS WINDOW.",1,MUTED);
    }
    label(d,x+18,y+245,d->app_store_message,1,INK);
}
static void draw_apps(const struct desktop *d,int x,int y,int w,int h){
    if(d->app_store_page){draw_app_store(d,x,y);return;}
    label(d,x+18,y+47,"SESSION PACKAGES",1,MUTED);
    const struct ninja_app *app=0;
    if(d->apps&&d->app_selected>=0&&d->app_selected<APP_LIMIT)app=&d->apps->entries[d->app_selected];
    if(d->app_view&&app&&app->kind){
        button(d,x+18,y+65,80,24,"B - BACK");
        label(d,x+18,y+103,app->title,2,INK);
        int cols=(w-36)/6;
        for(int i=0;app->body[i]&&i<APP_BODY_MAX;i++){
            char ch[2]={app->body[i],0};label(d,x+18+(i%cols)*6,y+132+(i/cols)*10,ch,1,INK);
        }
        if(app->kind==APP_COUNTER){
            number(d,x+18,y+h-66,app->count,2,INK);
            button(d,x+18,y+h-38,144,26,"SPACE - INCREMENT");
        }
    }else{
        button(d,x+18,y+64,138,25,"I - INSTALL DEMO");
        button(d,x+164,y+64,138,25,"P - DISK STORE");
        button(d,x+w-145,y+64,127,25,"R - REMOVE");
        for(int i=0;i<APP_LIMIT;i++){
            int row=y+98+i*30;
            rect(d,x+18,row,w-36,26,d->app_selected==i?SELECT:FIELD);
            number(d,x+27,row+9,(unsigned)i+1,1,d->app_selected==i?WHITE:MUTED);
            label(d,x+45,row+9,d->apps&&d->apps->entries[i].kind?d->apps->entries[i].title:"EMPTY SLOT",1,d->app_selected==i?WHITE:INK);
        }
        label(d,x+18,y+h-30,"CLICK OR 1-4 TO OPEN; B TO RETURN",1,MUTED);
        label(d,x+18,y+h-16,"IMPORT .NAP PACKAGES FROM STORAGE (F8)",1,MUTED);
    }
}
static unsigned storage_visible(const struct desktop *d){return (unsigned)(d->windows[4].h-136)/24;}
static unsigned preview_cols(const struct desktop *d){return (unsigned)(d->windows[4].w-48)/6;}
static unsigned preview_visible(const struct desktop *d){return (unsigned)(d->windows[4].h-150)/10;}
/* Count the exact rows emitted by the preview renderer. Bounded by 1024
 * bytes regardless of the disk's file length or untrusted contents. */
static unsigned preview_rows(const struct desktop *d){
    const struct storage_view *s=d->storage;
    unsigned cols=preview_cols(d),rows=1,c=0;
    for(unsigned i=0;i<s->preview_len&&i<STORAGE_PREVIEW;i++){
        unsigned ch=s->preview[i];
        if(ch=='\r')continue;
        if(ch=='\n'){rows++;c=0;continue;}
        if(c==cols){rows++;c=0;}
        c++;
    }
    return rows;
}
static void storage_scroll(struct desktop *d,int delta){
    struct storage_view *s=d->storage;
    if(!s)return;
    if(s->mode==ST_PREVIEW){
        unsigned total=preview_rows(d),visible=preview_visible(d);
        unsigned limit=total>visible?total-visible:0;
        s->preview_line=(unsigned)clamp((int)s->preview_line+delta,0,(int)limit);
        return;
    }
    if(!s->count)return;
    s->selected=(unsigned)clamp((int)s->selected+delta,0,(int)s->count-1);
    unsigned visible=storage_visible(d),limit=s->count>visible?s->count-visible:0;
    if(s->offset>limit)s->offset=limit;
    if(s->selected<s->offset)s->offset=s->selected;
    if(s->selected>=s->offset+visible)s->offset=s->selected-visible+1;
}
static int package_name(const struct storage_view *s){
    unsigned n=0;while(n<sizeof(s->title)&&s->title[n])n++;
    if(n<5||n==sizeof(s->title))return 0;
    const char *end=s->title+n-4;
    return end[0]=='.'&&(end[1]=='N'||end[1]=='n')&&(end[2]=='A'||end[2]=='a')&&(end[3]=='P'||end[3]=='p');
}
static int package_available(const struct storage_view *s){
    return s&&s->mode==ST_PREVIEW&&s->preview_len&&
           s->preview_len<=APP_PACKAGE_MAX&&s->preview_size==s->preview_len&&package_name(s);
}
static void preview_message(struct storage_view *s,const char *msg){
    unsigned i=0;while(i+1<sizeof(s->message)&&msg[i]){s->message[i]=msg[i];i++;}s->message[i]=0;
}
static enum desktop_event import_package(struct desktop *d){
    struct storage_view *s=d->storage;
    int slot=package_available(s)?app_install(d->apps,s->preview,s->preview_len):-1;
    if(slot<0){
        if(s)preview_message(s,"IMPORT REFUSED - INVALID, DUPLICATE, FULL OR TRUNCATED");
        return DESKTOP_IMPORT_REFUSED;
    }
    preview_message(s,"PACKAGE IMPORTED INTO RAM - NO DISK WRITES");
    d->app_selected=slot;d->app_view=0;d->app_store_page=0;open_window(d,3);
    return DESKTOP_APP_IMPORTED;
}
static void draw_storage(const struct desktop *d,int x,int y,int w,int h){
    const struct storage_view *v=d->storage;
    if(!v)return;
    label(d,x+18,y+47,v->title,1,INK);
    button(d,x+18,y+64,70,23,"B - BACK");
    button(d,x+w-116,y+64,44,23,"UP");
    button(d,x+w-66,y+64,48,23,"DOWN");
    if(v->mode==ST_PREVIEW){
        if(package_available(v))button(d,x+96,y+64,136,23,"I - IMPORT TO RAM");
        rect(d,x+18,y+98,w-36,h-137,FIELD);
        unsigned cols=preview_cols(d),lines=preview_visible(d),c=0,r=0;
        for(unsigned i=0;i<v->preview_len&&i<STORAGE_PREVIEW&&r<v->preview_line+lines;i++){
            uint8_t ch=v->preview[i];
            if(ch=='\r')continue;
            if(ch=='\n'){c=0;r++;continue;}
            if(c==cols){c=0;r++;}
            if(r>=v->preview_line+lines)break;
            if(r>=v->preview_line){
                char str[2]={ch>=32&&ch<127?(char)ch:'.',0};
                label(d,x+24+(int)c*6,y+105+(int)(r-v->preview_line)*10,str,1,INK);
            }
            c++;
        }
        label(d,x+18,y+h-35,"LINE",1,MUTED);number(d,x+48,y+h-35,v->preview_line+1,1,MUTED);
        label(d,x+86,y+h-35,"OF",1,MUTED);number(d,x+104,y+h-35,preview_rows(d),1,MUTED);
        number(d,x+170,y+h-35,v->preview_len,1,MUTED);label(d,x+210,y+h-35,"PREVIEW BYTES",1,MUTED);
    }else{
        button(d,x+96,y+64,110,23,"R - SATA SCAN");
        button(d,x+214,y+64,110,23,"U - USB SCAN");
        unsigned n=storage_visible(d);
        for(unsigned i=0;i<n&&v->offset+i<v->count;i++){
            unsigned j=v->offset+i;const struct storage_row *r=&v->rows[j];
            int row=y+98+(int)i*24;
            rect(d,x+18,row,w-36,22,j==v->selected?SELECT:FIELD);
            if(r->directory)rect(d,x+26,row+7,12,9,0xe4b35c);
            else rect(d,x+26,row+5,9,12,0xb6c7db);
            label(d,x+48,row+8,r->name,1,j==v->selected?WHITE:INK);
            if(r->bytes&&v->mode!=ST_FILES){number(d,x+w-104,row+8,(unsigned)(r->bytes/1048576),1,j==v->selected?WHITE:MUTED);label(d,x+w-42,row+8,"MB",1,j==v->selected?WHITE:MUTED);}
        }
        number(d,x+18,y+h-35,v->count,1,MUTED);label(d,x+56,y+h-35,"ITEMS / UP DOWN ENTER",1,MUTED);
    }
    label(d,x+18,y+h-20,v->message,1,MUTED);
}
/* Browser URLs and documents are case-sensitive; the original diagnostic
 * font uppercases letters. Keep that font intact and draw browser text
 * with independent lowercase and URL punctuation glyphs. */
static uint8_t web_glyph(unsigned c,unsigned r){
    static const uint8_t lower[26][7]={
        {0,0,14,1,15,17,15},{16,16,22,25,17,17,30},{0,0,14,17,16,17,14},
        {1,1,13,19,17,17,15},{0,0,14,17,31,16,14},{6,9,8,28,8,8,8},
        {0,0,15,17,15,1,14},{16,16,22,25,17,17,17},{4,0,12,4,4,4,14},
        {2,0,6,2,2,18,12},{16,16,18,20,24,20,18},{12,4,4,4,4,4,14},
        {0,0,26,21,21,21,21},{0,0,22,25,17,17,17},{0,0,14,17,17,17,14},
        {0,0,30,17,30,16,16},{0,0,15,17,15,1,1},{0,0,22,25,16,16,16},
        {0,0,15,16,14,1,30},{8,8,28,8,8,9,6},{0,0,17,17,17,19,13},
        {0,0,17,17,17,10,4},{0,0,17,17,21,21,10},{0,0,17,10,4,10,17},
        {0,0,17,17,15,1,14},{0,0,31,2,4,8,31}
    };
    if(c>='a'&&c<='z')return lower[c-'a'][r];
    static const struct {char c;uint8_t row[7];} punctuation[]={
        {'&',{12,18,20,8,21,18,13}},{'@',{14,17,23,21,23,16,14}},
        {'#',{10,10,31,10,31,10,10}},{'$',{4,15,20,14,5,30,4}},
        {'*',{0,21,14,31,14,21,0}},{';',{0,4,0,0,4,4,8}},
        {'\'',{4,4,8,0,0,0,0}},{'"',{10,10,0,0,0,0,0}},
        {'\\',{16,16,8,4,2,1,1}},{'|',{4,4,4,4,4,4,4}},
        {'~',{0,0,9,22,0,0,0}},{'^',{4,10,17,0,0,0,0}},
        {'`',{8,4,0,0,0,0,0}},{'{',{3,4,4,8,4,4,3}},{'}',{24,4,4,2,4,4,24}}
    };
    for(unsigned i=0;i<sizeof(punctuation)/sizeof(punctuation[0]);i++)
        if(c==(unsigned char)punctuation[i].c)return punctuation[i].row[r];
    return console_glyph_row((char)c,r);
}
static void web_label(const struct desktop *d,int x,int y,const char *s,uint32_t color){
    for(;*s;s++,x+=6)for(unsigned j=0;j<7;j++){
        uint8_t bits=web_glyph((unsigned char)*s,j);
        for(int i=0;i<5;i++)if(bits&(1u<<(4-i)))rect(d,x+i,y+(int)j,1,1,color);
    }
}
static void draw_browser(const struct desktop *d,int x,int y,int w,int h){
    const struct browser *b=&d->browser;
    int address_w=w-146;
    rect(d,x+16,y+44,address_w,26,EDGE);rect(d,x+17,y+45,address_w-2,24,FIELD);
    unsigned cols=(unsigned)(address_w-12)/6,at=b->url_len>cols?b->url_len-cols:0;
    web_label(d,x+22,y+54,b->url_len?b->url+at:"http://host/path",b->url_len?INK:MUTED);
    button(d,x+w-122,y+44,48,26,"GO");
    button(d,x+w-66,y+44,50,26,"STOP");
    const char *status="Enter an HTTP URL. Plaintext; no logins.";
    switch(b->state){
        case BROWSER_LOADING:status="Loading...";break;
        case BROWSER_READY:status=b->page.truncated?"HTTP text - preview truncated":"HTTP text - insecure connection";break;
        case BROWSER_INVALID:status="Invalid URL. Use http://host/path";break;
        case BROWSER_TLS_REQUIRED:status="HTTPS unavailable - TLS not integrated";break;
        case BROWSER_OFFLINE:status="Ethernet offline - use BCMNET in console";break;
        case BROWSER_FAILED:status="Request failed or unsupported HTTP response";break;
        case BROWSER_UNSUPPORTED:status="Only text/html and text/plain supported";break;
        case BROWSER_STOPPED:status="Request stopped";break;
        default:break;
    }
    web_label(d,x+18,y+78,status,MUTED);
    button(d,x+w-88,y+91,32,20,"UP");
    button(d,x+w-50,y+91,34,20,"DN");
    rect(d,x+16,y+115,w-32,h-151,EDGE);
    rect(d,x+17,y+116,w-34,h-153,FIELD);
    if(b->state==BROWSER_READY){
        char line[171];unsigned off=b->scroll,columns=(unsigned)(w-46)/6;
        for(int yy=y+123;yy+7<y+h-37&&off<b->page.length;yy+=12){
            off=browser_row(&b->page,off,columns,line,sizeof(line));web_label(d,x+23,yy,line,INK);
        }
    }else if(b->state==BROWSER_HOME){
        label(d,x+24,y+128,"NINJA WEB",2,INK);
        label(d,x+24,y+152,"Text-only HTTP reader",1,MUTED);
        label(d,x+24,y+172,"No scripts, cookies, forms or HTTPS.",1,MUTED);
    }
    label(d,x+18,y+h-24,"ENTER: GO   BACKSPACE: EDIT   UP/DOWN: SCROLL",1,MUTED);
}
static void browser_scroll(struct desktop *d,int direction){
    struct browser *b=&d->browser;
    if(b->state!=BROWSER_READY)return;
    unsigned cols=(unsigned)(d->windows[DESKTOP_BROWSER].w-46)/6;
    char line[171];unsigned at=0,prev=0;
    if(direction>0){at=browser_row(&b->page,b->scroll,cols,line,sizeof(line));if(at<b->page.length)b->scroll=at;}
    else {while(at<b->scroll){prev=at;at=browser_row(&b->page,at,cols,line,sizeof(line));}b->scroll=prev;}
}
static int launcher_step(const struct desktop *d){return min(62,(d->h-36-46)/DESKTOP_APPS);}
static int task_step(const struct desktop *d){return min(86,(d->w-136-102-(d->w>=760?86:0))/DESKTOP_APPS);}
#define WIFI_PANEL_W 312
#define WIFI_PANEL_H 348
#define WIFI_ROWS 5
static int wifi_x(const struct desktop *d){return d->w-WIFI_PANEL_W-8;}
static int wifi_y(const struct desktop *d){return d->h-36-WIFI_PANEL_H-4;}
static void wifi_symbol(const struct desktop *d,int x,int y,uint32_t color){
    int disabled=d->wifi.disabled||d->wifi.state==DESKTOP_WIFI_ABSENT||d->wifi.radio==AR_RADIO_OFF;
    /* Three stepped 5x7-style arcs and a dot; no implication of measured link. */
    rect(d,x+3,y,12,2,color);rect(d,x+1,y+2,4,2,color);rect(d,x+13,y+2,4,2,color);
    rect(d,x,y+4,3,2,color);rect(d,x+15,y+4,3,2,color);
    rect(d,x+5,y+5,8,2,color);rect(d,x+3,y+7,4,2,color);rect(d,x+11,y+7,4,2,color);
    rect(d,x+7,y+10,4,2,color);rect(d,x+8,y+14,2,2,color);
    if(disabled)for(int i=0;i<17;i++)rect(d,x+i,y+16-i,2,2,0x923948);
}
static void wifi_select(struct desktop *d,int at){
    desktop_wifi_password_clear(d);
    if(d->wifi.state!=DESKTOP_WIFI_RESULTS||!d->wifi.results.count)return;
    d->wifi.selected=clamp(at,0,(int)d->wifi.results.count-1);
    if(d->wifi.selected<(int)d->wifi.offset)d->wifi.offset=(unsigned)d->wifi.selected;
    else if(d->wifi.selected>=(int)d->wifi.offset+WIFI_ROWS)
        d->wifi.offset=(unsigned)(d->wifi.selected-WIFI_ROWS+1);
}
static void wifi_scroll(struct desktop *d,int delta){wifi_select(d,d->wifi.selected+delta);}
static void wifi_bars(const struct desktop *d,int x,int y,uint8_t raw,uint32_t ink,uint32_t muted){
    unsigned level=desktop_wifi_signal_bars(raw);
    if(!level){web_label(d,x+3,y+3,"?",ink);return;}
    for(unsigned i=0;i<4;i++){
        int h=3+3*(int)i;
        rect(d,x+5*(int)i,y+12-h,4,h,i<level?ink:muted);
    }
}
static void wifi_lock(const struct desktop *d,int x,int y,uint32_t ink){
    rect(d,x+2,y,5,1,ink);rect(d,x+1,y+1,1,3,ink);rect(d,x+7,y+1,1,3,ink);
    rect(d,x,y+4,9,7,ink);
}
static const char *wifi_security(unsigned security){
    if((security&(AR9287_RSN|AR9287_WPA))==(AR9287_RSN|AR9287_WPA))return "RSN+WPA";
    if(security&AR9287_RSN)return "RSN";
    if(security&AR9287_WPA)return "WPA";
    return security&AR9287_PRIVACY?"PROTECTED":"OPEN";
}
static enum desktop_event wifi_toggle(struct desktop *d){
    desktop_wifi_password_clear(d);
    d->wifi.open=!d->wifi.open;d->menu=0;d->drag=-1;
    return d->wifi.open?DESKTOP_WIFI_OPEN:DESKTOP_WIFI_CLOSE;
}
static void wifi_ssid_text(const struct ar9287_ap *a,char out[AR9287_SSID_MAX+1]){
    unsigned n=a->ssid_len<=AR9287_SSID_MAX?a->ssid_len:AR9287_SSID_MAX;
    for(unsigned i=0;i<n;i++)out[i]=a->ssid[i]>=32&&a->ssid[i]<=126?(char)a->ssid[i]:'?';
    out[n]=0;
}
static void draw_wifi_password(const struct desktop *d){
    int x=wifi_x(d),y=wifi_y(d);
    const struct desktop_wifi_password *p=&d->wifi.password;
    const struct ar9287_ap *a=wifi_selected_ap(d);
    rect(d,x+3,y+3,WIFI_PANEL_W,WIFI_PANEL_H,0x090b10);
    rect(d,x,y,WIFI_PANEL_W,WIFI_PANEL_H,EDGE);
    rect(d,x+1,y+1,WIFI_PANEL_W-2,WIFI_PANEL_H-2,FACE);
    rect(d,x+3,y+3,WIFI_PANEL_W-6,34,title_colors[d->wallpaper]);
    wifi_lock(d,x+18,y+13,WHITE);label(d,x+42,y+12,"WI-FI PASSWORD",2,WHITE);
    button(d,x+WIFI_PANEL_W-32,y+8,24,22,"X");
    label(d,x+16,y+47,"NETWORK",1,MUTED);
    if(a){
        char ssid[AR9287_SSID_MAX+1];wifi_ssid_text(a,ssid);
        web_label(d,x+16,y+62,ssid,INK);
        label(d,x+16,y+78,"BSSID:",1,MUTED);
        for(unsigned j=0;j<6;j++){
            hex(d,x+58+18*(int)j,y+78,a->bssid[j],2,INK);
            if(j<5)label(d,x+70+18*(int)j,y+78,":",1,INK);
        }
        label(d,x+16,y+91,a->wpa2_psk_ccmp?"WPA2 PSK/CCMP ADVERTISED":"RSN ADVERTISED - PSK NOT VERIFIED",1,MUTED);
    }
    rect(d,x+14,y+110,WIFI_PANEL_W-28,1,EDGE);
    label(d,x+16,y+123,"PASSWORD FORMAT TEST",1,INK);
    label(d,x+16,y+139,"USE A TEST PASSWORD ONLY",1,SELECT);
    label(d,x+16,y+155,"8-63 ASCII CHARACTERS OR 64 HEX DIGITS",1,MUTED);
    rect(d,x+15,y+174,WIFI_PANEL_W-30,27,EDGE);
    rect(d,x+16,y+175,WIFI_PANEL_W-32,25,FIELD);
    /* The renderer never reads the secret bytes. Only bounded length. */
    unsigned n=p->length<=DESKTOP_WIFI_PASSWORD_MAX?p->length:0;
    char mask[44];unsigned at=0;
    if(n>40){mask[at++]='.';mask[at++]='.';mask[at++]='.';n=40;}
    while(n--)mask[at++]='*';
    mask[at]=0;web_label(d,x+20,y+184,mask,INK);
    number(d,x+16,y+208,p->length,1,MUTED);label(d,x+35,y+208,"/ 64 CHARACTERS",1,MUTED);
    const char *status="NOT SENT OR SAVED";
    switch(p->state){
        case WIFI_PASSWORD_LENGTH:status="INVALID LENGTH - CLEARED";break;
        case WIFI_PASSWORD_HEX:status="64 CHARACTERS MUST BE HEX - CLEARED";break;
        case WIFI_PASSWORD_OVERFLOW:status=p->length?"MAX 64 - BACKSPACE TO EDIT":"TOO LONG - CLEARED";break;
        case WIFI_PASSWORD_FORMAT_OK:status="FORMAT VALID - PASSWORD CLEARED";break;
        default:break;
    }
    web_label(d,x+16,y+230,status,p->state==WIFI_PASSWORD_FORMAT_OK?0x27634f:INK);
    button(d,x+16,y+254,128,26,"CHECK FORMAT");
    button(d,x+152,y+254,144,26,"CANCEL");
    label(d,x+16,y+293,"AUTHENTICATION NOT AVAILABLE YET",1,MUTED);
    label(d,x+16,y+308,"NO CONNECTION WILL BE ATTEMPTED",1,MUTED);
    label(d,x+16,y+WIFI_PANEL_H-16,"ENTER: CHECK  ESC: CANCEL",1,MUTED);
}
static void draw_wifi(const struct desktop *d){
    int x=wifi_x(d),y=wifi_y(d);
    const struct desktop_wifi *v=&d->wifi;
    rect(d,x+3,y+3,WIFI_PANEL_W,WIFI_PANEL_H,0x090b10);
    rect(d,x,y,WIFI_PANEL_W,WIFI_PANEL_H,EDGE);
    rect(d,x+1,y+1,WIFI_PANEL_W-2,WIFI_PANEL_H-2,FACE);
    rect(d,x+3,y+3,WIFI_PANEL_W-6,34,title_colors[d->wallpaper]);
    wifi_symbol(d,x+13,y+12,WHITE);label(d,x+42,y+12,"WI-FI",2,WHITE);
    button(d,x+WIFI_PANEL_W-32,y+8,24,22,"X");
    if(v->state!=DESKTOP_WIFI_ABSENT)button(d,x+WIFI_PANEL_W-108,y+8,68,22,v->disabled?"TURN ON":"TURN OFF");
    label(d,x+14,y+45,v->disabled?"WI-FI DISABLED BY OS":"WIRELESS: NOT CONNECTED",1,INK);
    label(d,x+14,y+60,v->radio==AR_RADIO_ON?"RF SWITCH: ON":
        v->radio==AR_RADIO_OFF?"RF SWITCH: OFF":"RF SWITCH: UNKNOWN",1,MUTED);
    if(v->disabled){
        label(d,x+14,y+80,"NEW WIRELESS ACTIVITY BLOCKED",1,INK);
        label(d,x+14,y+94,"PHYSICAL RF SWITCH UNCHANGED",1,MUTED);
        label(d,x+14,y+WIFI_PANEL_H-16,"T: TURN ON  ESC: CLOSE",1,MUTED);
        return;
    }
    if(v->state==DESKTOP_WIFI_RESULTS)label(d,x+WIFI_PANEL_W-76,y+50,"CACHED",1,MUTED);
    else button(d,x+WIFI_PANEL_W-82,y+41,66,24,v->state==DESKTOP_WIFI_SCANNING?"CANCEL":"SCAN");
    const char *status,*detail;
    switch(v->state){
        case DESKTOP_WIFI_NO_ROM:status="AR9287 DETECTED";detail="NO VALID CACHED BOARD CALIBRATION";break;
        case DESKTOP_WIFI_RADIO_OFF:status="LAST RF SWITCH SAMPLE: OFF";detail="LIVE SCAN NOT ENABLED";break;
        case DESKTOP_WIFI_RADIO_UNKNOWN:status="PLATFORM RADIO STATE UNKNOWN";detail="LIVE SCAN NOT ENABLED";break;
        case DESKTOP_WIFI_BACKEND_PENDING:status="BOARD CALIBRATION CACHED";detail="LIVE SCAN BACKEND NOT READY";break;
        case DESKTOP_WIFI_SCANNING:status="PASSIVE SURVEY RUNNING";detail="WAITING FOR ISOLATED RESULTS";break;
        case DESKTOP_WIFI_RESULTS:status="PASSIVE SURVEY COMPLETE";detail=
            (v->results.full||v->results.saturated)?"PARTIAL COVERAGE: SCAN LIMIT":"PASSIVE SNAPSHOT / NO CONNECT SUPPORT";break;
        case DESKTOP_WIFI_RESET_READY:status="MAC RESET / PLL VERIFIED";detail="PHY INACTIVE; NO LIVE SCAN";break;
        case DESKTOP_WIFI_INI_READY:status="INI / BOARD SETTINGS STAGED";detail="PHY INACTIVE; NO LIVE SCAN";break;
        case DESKTOP_WIFI_INI_REFUSED:status="INI PREPARATION REFUSED";detail="NO LIVE SCAN; REBOOT TO RETRY";break;
        case DESKTOP_WIFI_RESET_REFUSED:status="MAC RESET PREPARATION REFUSED";detail="NO LIVE SCAN; REBOOT TO RETRY";break;
        case DESKTOP_WIFI_FAILED:status="WI-FI PREPARATION OR SCAN REFUSED";detail="NO VERIFIED RESULTS AVAILABLE";break;
        default:status="NO SUPPORTED WI-FI ADAPTER";detail="LIVE SCAN NOT ENABLED";break;
    }
    web_label(d,x+14,y+76,status,INK);web_label(d,x+14,y+90,detail,MUTED);
    if(v->state==DESKTOP_WIFI_SCANNING||v->state==DESKTOP_WIFI_RESULTS||
       (v->state==DESKTOP_WIFI_FAILED&&v->candidates)){
        label(d,x+14,y+106,"CHANNELS SCANNED:",1,MUTED);
        number(d,x+129,y+106,v->completed,1,MUTED);
        label(d,x+150,y+106,"/",1,MUTED);number(d,x+164,y+106,v->candidates,1,MUTED);
    }else if(v->candidates){label(d,x+14,y+106,"CANDIDATE CHANNELS:",1,MUTED);number(d,x+135,y+106,v->candidates,1,MUTED);}
    if(v->state==DESKTOP_WIFI_RESULTS){
        label(d,x+14,y+122,"ACCESS POINTS:",1,INK);number(d,x+103,y+122,v->results.count,1,INK);
        if(v->results.count>WIFI_ROWS){
            number(d,x+147,y+122,v->offset+1,1,MUTED);label(d,x+160,y+122,"-",1,MUTED);
            number(d,x+171,y+122,min((int)v->results.count,(int)v->offset+WIFI_ROWS),1,MUTED);
        }
    }else label(d,x+14,y+122,"AVAILABLE NETWORKS",1,INK);
    if(v->state==DESKTOP_WIFI_RESULTS&&v->results.count>1){
        button(d,x+WIFI_PANEL_W-70,y+115,26,19,"UP");
        button(d,x+WIFI_PANEL_W-40,y+115,26,19,"DN");
    }
    rect(d,x+13,y+138,WIFI_PANEL_W-26,146,EDGE);
    rect(d,x+14,y+139,WIFI_PANEL_W-28,144,FIELD);
    if(v->state!=DESKTOP_WIFI_RESULTS||!v->results.count){
        label(d,x+23,y+151,v->state==DESKTOP_WIFI_RESULTS?"NO VALID AP BEACONS":"NO SCAN RESULTS",1,MUTED);
        label(d,x+23,y+166,v->state==DESKTOP_WIFI_RESULTS?"NETWORKS MAY STILL BE PRESENT":"NOT A CONFIRMED EMPTY NETWORK LIST",1,MUTED);
        if(v->state==DESKTOP_WIFI_SCANNING)
            label(d,x+23,y+187,"ESC: CANCEL BETWEEN CHANNELS",1,MUTED);
        if(v->state==DESKTOP_WIFI_FAILED&&v->channel){
            label(d,x+23,y+187,"CHANNEL:",1,INK);number(d,x+85,y+187,v->channel,1,INK);
            label(d,x+130,y+187,"PHY:",1,INK);number(d,x+165,y+187,v->phy.phase,1,INK);
            label(d,x+210,y+187,"RX:",1,INK);number(d,x+239,y+187,v->rx.phase,1,INK);
            label(d,x+23,y+200,"REG:",1,INK);hex(d,x+55,y+200,
                v->rx.reg?v->rx.reg:v->phy.reg,4,INK);
            label(d,x+23,y+213,"OBS:",1,INK);hex(d,x+55,y+213,
                v->rx.reg?v->rx.observed:v->phy.observed,8,INK);
        }
        if(v->state==DESKTOP_WIFI_INI_REFUSED){
            label(d,x+23,y+187,"INI PHASE:",1,INK);number(d,x+95,y+187,v->ini.phase,1,INK);
            label(d,x+165,y+187,"INDEX:",1,INK);number(d,x+210,y+187,v->ini.index,1,INK);
            label(d,x+23,y+200,"REG:",1,INK);hex(d,x+55,y+200,v->ini.reg,4,INK);
            label(d,x+23,y+213,"OBS:",1,INK);hex(d,x+55,y+213,v->ini.observed,8,INK);
        }
        if(v->state==DESKTOP_WIFI_RESET_REFUSED){
            label(d,x+23,y+187,"PREP PHASE:",1,INK);number(d,x+95,y+187,v->reset.phase,1,INK);
            label(d,x+23,y+200,"REG:",1,INK);hex(d,x+55,y+200,v->reset.reg,4,INK);
            label(d,x+23,y+213,"OBS:",1,INK);hex(d,x+55,y+213,v->reset.observed,8,INK);
        }
    }else for(unsigned row=0;row<WIFI_ROWS;row++){
        unsigned at=v->offset+row;if(at>=v->results.count)break;
        const struct ar9287_ap *a=&v->results.aps[at];int ry=y+142+(int)row*28;
        char ssid[AR9287_SSID_MAX+1];wifi_ssid_text(a,ssid);unsigned n=a->ssid_len;
        int selected=(int)at==v->selected;
        uint32_t fg=selected?WHITE:INK,sub=selected?WHITE:MUTED;
        if(selected)rect(d,x+17,ry-2,WIFI_PANEL_W-34,26,SELECT);
        web_label(d,x+21,ry,n?ssid:"(hidden network)",fg);
        if(a->security&AR9287_PRIVACY)wifi_lock(d,x+243,ry,fg);
        wifi_bars(d,x+265,ry,a->rssi,fg,selected?0xb98994:FACE);
        label(d,x+21,ry+12,"CH",1,sub);number(d,x+39,ry+12,a->channel,1,sub);
        label(d,x+67,ry+12,wifi_security(a->security),1,sub);
        label(d,x+201,ry+12,"RSSI",1,sub);
        if(ar9287_rssi_known(a->rssi))number(d,x+231,ry+12,a->rssi,1,sub);
        else label(d,x+231,ry+12,"N/A",1,sub);
        rect(d,x+18,ry+24,WIFI_PANEL_W-36,1,0xd8d4ce);
    }
    if(v->state==DESKTOP_WIFI_RESULTS){
        if(v->selected>=0&&(unsigned)v->selected<v->results.count){
            const struct ar9287_ap *a=&v->results.aps[v->selected];
            label(d,x+14,y+290,"BSSID:",1,MUTED);
            for(unsigned j=0;j<6;j++){
                hex(d,x+56+18*(int)j,y+290,a->bssid[j],2,INK);
                if(j<5)label(d,x+68+18*(int)j,y+290,":",1,INK);
            }
        }
        if(wifi_password_eligible(d))button(d,x+214,y+285,84,19,"PASSWORD");
        else if(wifi_selected_ap(d))label(d,x+218,y+290,
            wifi_selected_ap(d)->security&AR9287_PRIVACY?"UNAVAILABLE":"NO PASSWORD",1,MUTED);
        label(d,x+14,y+304,"BEACONS:",1,MUTED);number(d,x+68,y+304,v->results.accepted,1,INK);
        label(d,x+116,y+304,"DROPPED:",1,MUTED);number(d,x+170,y+304,v->results.dropped,1,INK);
        label(d,x+14,y+316,(v->results.saturated||v->results.full)?
            "LIMIT REACHED - REBOOT TO RESCAN":"REBOOT TO RESCAN",1,MUTED);
        label(d,x+14,y+WIFI_PANEL_H-16,wifi_password_eligible(d)?"ENTER: PASSWORD  ESC: CLOSE":
            v->results.count?"UP/DN: SELECT  ESC: CLOSE":"ESC: CLOSE",1,MUTED);
    }else label(d,x+14,y+WIFI_PANEL_H-16,v->state==DESKTOP_WIFI_SCANNING?
        "ESC: CANCEL":"ENTER: SCAN  ESC: CLOSE",1,MUTED);
}
static void draw_window(const struct desktop *d,int id){
    const struct desktop_window *v=&d->windows[id];
    int x=v->x,y=v->y,w=v->w,h=v->h;
    uint32_t a=accents[d->wallpaper];
    if(!v->maximized)rect(d,x+5,y+6,w,h,0x090b10);
    rect(d,x,y,w,h,EDGE);rect(d,x+1,y+1,w-2,h-2,FACE);
    rect(d,x+1,y+1,w-2,1,HI);rect(d,x+1,y+1,1,h-2,HI);
    rect(d,x+3,y+3,w-6,32,id==d->active?title_colors[d->wallpaper]:0x69666e);
    icon(d,id,x+9,y+7,icon_colors[id]);
    label(d,x+42,y+12,titles[id],2,WHITE);
    button(d,x+w-94,y+6,25,24,"");
    rect(d,x+w-87,y+22,11,2,INK);
    button(d,x+w-64,y+6,25,24,"");
    if(v->maximized){rect(d,x+w-55,y+10,12,10,INK);rect(d,x+w-54,y+12,10,7,FACE);}
    rect(d,x+w-58,y+13,12,10,INK);rect(d,x+w-57,y+15,10,7,FACE);
    button(d,x+w-34,y+6,25,24,"");
    label(d,x+w-26,y+12,"X",2,0x762b3d);
    if(id==0){
        button(d,x+18,y+43,110,24,"O - OVERVIEW");
        button(d,x+136,y+43,120,24,"D - DEVICES");
        rect(d,x+(d->device_tab?136:18),y+66,d->device_tab?120:110,2,a);
        if(d->device_tab){
            button(d,x+w-116,y+43,44,24,"UP");
            button(d,x+w-66,y+43,48,24,"DOWN");
            label(d,x+18,y+78,"PCI ADDRESS",1,MUTED);
            label(d,x+108,y+78,"VENDOR:DEVICE",1,MUTED);
            label(d,x+214,y+78,"CLASS / INTERFACE",1,MUTED);
            for(unsigned i=0;i<device_rows(d)&&d->pci_offset+i<d->pci_count;i++){
                const struct pci_device *p=&d->pci[d->pci_offset+i];
                int row=y+91+(int)i*20;
                rect(d,x+18,row,w-36,18,FIELD);
                hex(d,x+24,row+5,p->bus,2,INK);label(d,x+36,row+5,":",1,INK);
                hex(d,x+42,row+5,p->slot,2,INK);label(d,x+54,row+5,".",1,INK);
                hex(d,x+60,row+5,p->function,1,INK);
                hex(d,x+108,row+5,p->vendor,4,INK);label(d,x+132,row+5,":",1,INK);
                hex(d,x+138,row+5,p->device_id,4,INK);
                hex(d,x+214,row+5,p->class_code,2,INK);hex(d,x+232,row+5,p->subclass,2,INK);
                hex(d,x+250,row+5,p->interface,2,INK);
                const char *kind=p->class_code==1?"STORAGE":p->class_code==2?"NETWORK":p->class_code==3?"DISPLAY":
                    p->class_code==4?"MULTIMEDIA":p->class_code==6?"BRIDGE":p->class_code==12&&p->subclass==3?"USB":"OTHER";
                label(d,x+278,row+5,kind,1,INK);
            }
            if(!d->pci_count)label(d,x+18,y+98,"NO PCI SNAPSHOT",1,MUTED);
            label(d,x+18,y+h-20,"DETECTED ONLY - UP/DOWN TO SCROLL",1,MUTED);
            if(d->pci_devices>d->pci_count)label(d,x+w-100,y+h-20,"TRUNCATED",1,MUTED);
        }else{
            label(d,x+20,y+81,"NINJA-OS / 0.23 DEV",2,title_colors[d->wallpaper]);
            label(d,x+20,y+106,"CPU VENDOR",1,MUTED);label(d,x+155,y+103,d->vendor,2,INK);
            label(d,x+20,y+135,"FREE MEMORY (MIB)",1,MUTED);number(d,x+155,y+132,d->free_mib,2,INK);
            label(d,x+20,y+164,"PCI DEVICES",1,MUTED);number(d,x+155,y+161,d->pci_devices,2,INK);
            label(d,x+20,y+193,"FRAMEBUFFER",1,MUTED);number(d,x+155,y+190,d->fb_w,2,INK);
            label(d,x+225,y+190,"X",2,MUTED);number(d,x+250,y+190,d->fb_h,2,INK);
            label(d,x+20,y+217,"UI CANVAS",1,MUTED);number(d,x+155,y+217,(unsigned)d->w,1,INK);
            label(d,x+193,y+217,"X",1,MUTED);number(d,x+207,y+217,(unsigned)d->h,1,INK);
            number(d,x+252,y+217,d->ui_scale,1,INK);label(d,x+276,y+217,"%",1,INK);
            label(d,x+20,y+238,"ETHERNET",1,MUTED);
            label(d,x+155,y+238,d->network_state==2?"DHCP LEASED":d->network_state==1?"ACQUIRING":"OFFLINE",1,INK);
            if(d->network_state==2){
                for(unsigned i=0;i<4;i++){
                    number(d,x+252+(int)i*24,y+238,d->network_ip[i],1,INK);
                    if(i!=3)label(d,x+270+(int)i*24,y+238,".",1,INK);
                }
            }
            label(d,x+20,y+h-25,"FIRMWARE DISPLAY MODE / READ ONLY",1,MUTED);
        }
    }else if(id==1){
        label(d,x+18,y+49,"RAM NOTE - NOT SAVED TO DISK",1,MUTED);
        rect(d,x+16,y+68,w-32,h-100,FIELD);
        int cols=(w-48)/12,rows=(h-120)/18,c=0,row=0;
        for(unsigned i=0;i<d->note_len&&row<rows;i++){
            char ch=d->notes[i];
            if(ch=='\n'){c=0;row++;continue;}
            if(c==cols){c=0;row++;}
            if(row>=rows)break;
            char s[2]={ch,0};label(d,x+24+c*12,y+77+row*18,s,2,INK);c++;
        }
        if(row<rows&&c<cols&&id==d->active)rect(d,x+24+c*12,y+77+row*18,2,14,a);
        label(d,x+18,y+h-21,"TYPE TO EDIT",1,MUTED);number(d,x+w-65,y+h-21,d->note_len,1,MUTED);
    }else if(id==2){
        label(d,x+18,y+52,"CHOOSE YOUR BACKDROP",1,MUTED);
        int cell=(w-64)/3;
        for(int i=0;i<3;i++){
            int l=x+18+i*(cell+13);
            rect(d,l,y+77,cell,72,i==d->wallpaper?accents[i]:0x414b5a);
            rect(d,l+3,y+80,cell-6,66,i==1?0x152633:i==2?0x281b31:0x231417);
            rect(d,l+12,y+104,cell-24,4,accents[i]);
            label(d,l+9,y+156,i==0?"CRIMSON":i==1?"STEEL":"VIOLET",1,INK);
        }
        label(d,x+18,y+176,"POINTER SPEED",1,MUTED);
        for(int i=0;i<3;i++){
            int l=x+18+i*(cell+13);
            rect(d,l,y+190,cell,27,d->pointer_speed==i+1?a:0x414b5a);
            rect(d,l+2,y+192,cell-4,23,FIELD);
            label(d,l+8,y+200,i==0?"4 - 1X":i==1?"5 - 2X":"6 - 3X",1,INK);
        }
        label(d,x+18,y+224,"DESKTOP SCALE (FIRMWARE MODE UNCHANGED)",1,MUTED);
        for(int i=0;i<3;i++){
            unsigned scale=100+(unsigned)i*25;
            int sw,sh,l=x+18+i*(cell+13);
            int available=scaled_size(d->fb_w,d->fb_h,scale,&sw,&sh);
            rect(d,l,y+235,cell,25,d->ui_scale==scale?a:EDGE);
            rect(d,l+2,y+237,cell-4,21,available?FIELD:FACE);
            label(d,l+8,y+244,available?(i==0?"7 - 100%":i==1?"8 - 125%":"9 - 150%"):
                  (i==1?"8 - N/A":"9 - N/A"),1,available?INK:MUTED);
        }
        label(d,x+18,y+h-14,"SESSION ONLY / 1-3 THEME / 4-6 POINTER / 7-9 SCALE",1,MUTED);
    }else if(id==3)draw_apps(d,x,y,w,h);else if(id==DESKTOP_BROWSER)draw_browser(d,x,y,w,h);else draw_storage(d,x,y,w,h);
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
    for(int i=0;i<DESKTOP_APPS;i++){
        int y=46+i*launcher_step(d);
        if(d->active==i)rect(d,8,y,70,launcher_step(d)-3,0x67313e);
        icon(d,i,31,y+4,icon_colors[i]);
        int len=0;while(icon_names[i][len])len++;
        label(d,8+(70-len*6)/2,y+33,icon_names[i],1,WHITE);
        label(d,37,y+45,shortcuts[i],1,0xc5bfc8);
    }
    for(int i=0;i<DESKTOP_APPS;i++)if(visible(&d->windows[d->z[i]]))draw_window(d,d->z[i]);
    int bar=d->h-36;
    rect(d,0,bar,d->w,36,FACE);rect(d,0,bar,d->w,2,HI);
    rect(d,0,bar+35,d->w,1,EDGE);
    rect(d,8,bar+5,86,26,d->menu?0x512330:title_colors[d->wallpaper]);
    rect(d,9,bar+6,84,1,0xe7b5be);
    label(d,15,bar+11,"START",2,WHITE);label(d,78,bar+15,"F6",1,WHITE);
    for(int i=0;i<DESKTOP_APPS;i++)if(d->windows[i].open){
        int step=task_step(d),x=102+i*step;
        int active=i==d->active;
        rect(d,x,bar+5,step-4,26,EDGE);
        rect(d,x+1,bar+6,step-6,24,active?0xbeb8b4:FACE);
        if(!active)rect(d,x+1,bar+6,step-6,1,HI);
        if(active)rect(d,x+1,bar+28,step-6,2,title_colors[d->wallpaper]);
        char title[14];unsigned n=0;while(titles[i][n]&&n<(unsigned)(step-12)/6){title[n]=titles[i][n];n++;}title[n]=0;label(d,x+7,bar+15,title,1,INK);
    }
    if(d->w>=760)label(d,d->w-222,bar+15,d->network_state==2?"NET: LEASED":d->network_state==1?"NET: DHCP":"NET: OFFLINE",1,INK);
    button(d,d->w-136,bar+5,28,26,"");
    wifi_symbol(d,d->w-131,bar+10,!d->wifi.disabled&&d->wifi.radio==AR_RADIO_ON?INK:MUTED);
    if(d->wifi.open)rect(d,d->w-135,bar+28,26,2,SELECT);
    char time[6]="--:--";
    if(d->clock_valid){
        time[0]=(char)('0'+d->clock_hour/10);time[1]=(char)('0'+d->clock_hour%10);
        time[3]=(char)('0'+d->clock_minute/10);time[4]=(char)('0'+d->clock_minute%10);
    }
    rect(d,d->w-104,bar+5,72,26,EDGE);
    rect(d,d->w-103,bar+6,70,24,FIELD);
    label(d,d->w-98,bar+11,time,2,INK);
    button(d,d->w-28,bar+5,22,26,"");
    rect(d,d->w-24,bar+10,14,12,d->hidden_mask?SELECT:INK);
    rect(d,d->w-23,bar+11,12,9,FIELD);
    rect(d,d->w-24,bar+24,14,2,INK);
    if(d->menu){
        int top=bar-MENU_H;
        rect(d,8,top,230,MENU_H,EDGE);rect(d,9,top+1,228,MENU_H-2,FACE);
        rect(d,11,top+3,224,28,title_colors[d->wallpaper]);
        label(d,20,top+10,"NINJA-OS",2,WHITE);label(d,150,top+14,"W: WI-FI",1,WHITE);
        for(int i=0;i<DESKTOP_APPS;i++){
            int y=top+34+i*31;
            rect(d,13,y,220,29,FIELD);
            icon(d,i,19,y+2,icon_colors[i]);
            label(d,54,y+10,titles[i],1,INK);
            number(d,211,y+10,(unsigned)i+1,1,MUTED);
        }
        rect(d,13,top+222,220,1,EDGE);
        button(d,13,top+227,220,27,"CONSOLE     F4");
    }
    if(d->wifi.open){
        if(d->wifi.password.state!=WIFI_PASSWORD_CLOSED)draw_wifi_password(d);
        else draw_wifi(d);
    }
    cursor_draw(d);
    return canvas;
}
enum desktop_event desktop_key(struct desktop *d,int key){
    /* Password input takes exclusive keyboard focus. */
    if(d->wifi.password.state!=WIFI_PASSWORD_CLOSED)return wifi_password_key(d,key);
    /* Modal preview: never pass unrelated input through to the workspace. */
    if(d->app_store_confirm)
        return key=='y'||key=='Y'?DESKTOP_APP_STORE_CONFIRM:DESKTOP_APP_STORE_CANCEL;
    if(d->wifi.open){
        if(key==27||key==DESKTOP_KEY_F5)return wifi_toggle(d);
        if((key=='t'||key=='T')&&d->wifi.state!=DESKTOP_WIFI_ABSENT)return DESKTOP_WIFI_POWER;
        if(d->wifi.disabled)return DESKTOP_NONE;
        if(key=='\n'&&d->wifi.state==DESKTOP_WIFI_RESULTS)return wifi_password_open(d);
        if(key=='\n'||key=='r'||key=='R')return d->wifi.state==DESKTOP_WIFI_RESULTS||d->wifi.state==DESKTOP_WIFI_SCANNING?DESKTOP_NONE:DESKTOP_WIFI_SCAN;
        if(key==DESKTOP_KEY_UP||key==DESKTOP_KEY_DOWN){wifi_scroll(d,key==DESKTOP_KEY_UP?-1:1);return DESKTOP_REDRAW;}
        if(key==DESKTOP_KEY_F4||key==DESKTOP_KEY_F11||key==DESKTOP_KEY_F6){
            desktop_wifi_password_clear(d);d->wifi.open=0;
        }
        else return DESKTOP_NONE;
    }
    if(key==DESKTOP_KEY_F11)return show_desktop(d);
    if(key==DESKTOP_KEY_F6){d->menu=!d->menu;return DESKTOP_START;}
    if(d->menu){
        if(key==27){d->menu=0;return DESKTOP_START;}
        if(key>='1'&&key<='6')return open_window(d,key-'1');
        if(key=='w'||key=='W')return wifi_toggle(d);
        if(key!=DESKTOP_KEY_F4)return DESKTOP_NONE;
    }
    if(key==DESKTOP_KEY_F7)return open_window(d,3);
    if(key==DESKTOP_KEY_F8)return open_window(d,4);
    if(key==DESKTOP_KEY_F12)return open_window(d,DESKTOP_BROWSER);
    if(key==27||key==DESKTOP_KEY_F4)return DESKTOP_QUIT;
    if(key==DESKTOP_KEY_F9&&d->active>=0)return minimize_window(d,d->active);
    if(key==DESKTOP_KEY_F10&&d->active>=0)return toggle_maximize(d,d->active);
    if(key==DESKTOP_KEY_F5&&d->active>=0){close_window(d,d->active);return DESKTOP_CLOSED;}
    if(key>=DESKTOP_KEY_F1&&key<=DESKTOP_KEY_F3)return open_window(d,key-DESKTOP_KEY_F1);
    if(key==9){
        for(int i=1;i<=DESKTOP_APPS;i++){
            int id=(d->active+i)%DESKTOP_APPS;
            if(d->windows[id].open)return open_window(d,id);
        }
        return open_window(d,0);
    }
    if(d->active==DESKTOP_BROWSER){
        struct browser *b=&d->browser;
        if(key=='\n')return DESKTOP_BROWSER_GO;
        if(key==DESKTOP_KEY_UP||key==DESKTOP_KEY_DOWN){browser_scroll(d,key==DESKTOP_KEY_UP?-1:1);return DESKTOP_REDRAW;}
        if(b->state==BROWSER_LOADING)return DESKTOP_NONE;
        if(key=='\b'&&b->url_len){b->url[--b->url_len]=0;b->state=BROWSER_HOME;return DESKTOP_REDRAW;}
        if(key>=33&&key<=126&&b->url_len<BROWSER_URL_MAX){b->url[b->url_len++]=(char)key;b->url[b->url_len]=0;b->state=BROWSER_HOME;return DESKTOP_REDRAW;}
        return DESKTOP_NONE;
    }
    if(d->active==0){
        if(key=='d'||key=='D'){d->device_tab=1;return DESKTOP_DEVICES;}
        if(key=='o'||key=='O'){d->device_tab=0;return DESKTOP_OVERVIEW;}
        if(d->device_tab&&(key==DESKTOP_KEY_UP||key==DESKTOP_KEY_DOWN)){
            device_scroll(d,key==DESKTOP_KEY_UP?-1:1);return DESKTOP_REDRAW;
        }
    }
    if(d->active==4&&d->storage){
        if(key=='r'||key=='R')return DESKTOP_STORAGE_SCAN;
        if(key=='u'||key=='U')return DESKTOP_STORAGE_USB;
        if(key=='b'||key=='B'||key=='\b')return DESKTOP_STORAGE_BACK;
        if(key=='i'||key=='I'){
            if(d->storage->mode==ST_PREVIEW)return import_package(d);
            return DESKTOP_NONE;
        }
        if(key=='\n')return d->storage->mode==ST_PREVIEW?DESKTOP_NONE:DESKTOP_STORAGE_ENTRY;
        if(key==DESKTOP_KEY_UP||key==DESKTOP_KEY_DOWN){storage_scroll(d,key==DESKTOP_KEY_UP?-1:1);return DESKTOP_REDRAW;}
    }
    if(d->active>=0&&key>=DESKTOP_KEY_UP&&key<=DESKTOP_KEY_RIGHT){
        struct desktop_window *v=&d->windows[d->active];
        if(v->maximized)return DESKTOP_NONE;
        move_window(d,d->active,v->x+(key==DESKTOP_KEY_RIGHT?16:key==DESKTOP_KEY_LEFT?-16:0),
                    v->y+(key==DESKTOP_KEY_DOWN?16:key==DESKTOP_KEY_UP?-16:0));return DESKTOP_MOVED;
    }
    if(d->active==2&&key>='1'&&key<='3'){d->wallpaper=key-'1';return DESKTOP_WALLPAPER;}
    if(d->active==2&&key>='4'&&key<='6'){d->pointer_speed=key-'3';return DESKTOP_SPEED;}
    if(d->active==2&&key>='7'&&key<='9')return change_scale(d,100+(unsigned)(key-'7')*25);
    if(d->active==3){
        if(d->app_store_page){
            if(key=='b'||key=='B'){d->app_store_page=0;return DESKTOP_REDRAW;}
            if(key=='d'||key=='D')return DESKTOP_APP_STORE_DISK;
            if(key=='p'||key=='P')return DESKTOP_APP_STORE_PART;
            if(key=='l'||key=='L')return DESKTOP_APP_STORE_LOAD;
            if(key=='s'||key=='S')return DESKTOP_APP_STORE_SAVE;
            return DESKTOP_NONE;
        }
        if(d->app_view){
            if(key=='b'||key=='B'){d->app_view=0;return DESKTOP_REDRAW;}
            if(key==' '&&app_increment(d->apps,(unsigned)d->app_selected))return DESKTOP_APP_INCREMENT;
        }else{
            if(key=='p'||key=='P')return open_app_store(d);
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
    if(d->wifi.password.state!=WIFI_PASSWORD_CLOSED){
        if(!d->wifi.open||!wifi_password_eligible(d)){
            desktop_wifi_password_clear(d);return DESKTOP_REDRAW;
        }
        if(pressed){
            int x=wifi_x(d),y=wifi_y(d);
            if(hit(d->mx,d->my,x+16,y+254,128,26))return wifi_password_check(d);
            if(hit(d->mx,d->my,x+152,y+254,144,26)||
               hit(d->mx,d->my,x+WIFI_PANEL_W-32,y+8,24,22)||
               !hit(d->mx,d->my,x,y,WIFI_PANEL_W,WIFI_PANEL_H)){
                desktop_wifi_password_clear(d);return DESKTOP_REDRAW;
            }
        }
        return moved?DESKTOP_CURSOR:DESKTOP_NONE;
    }
    if(d->app_store_confirm){
        const struct desktop_window *v=&d->windows[3];
        if(pressed){
            if(hit(d->mx,d->my,v->x+18,v->y+178,144,26))return DESKTOP_APP_STORE_CONFIRM;
            return DESKTOP_APP_STORE_CANCEL;
        }
        return moved?DESKTOP_CURSOR:DESKTOP_NONE;
    }
    if(d->drag>=0){
        struct desktop_window *v=&d->windows[d->drag];
        int x=v->x,y=v->y;
        move_window(d,d->drag,d->mx-d->dx,d->my-d->dy);
        if(x!=v->x||y!=v->y)return DESKTOP_MOVED;
        return moved?DESKTOP_CURSOR:DESKTOP_NONE;
    }
    if(pressed){
        int bar=d->h-36;
        if(hit(d->mx,d->my,d->w-136,bar+5,28,26))return wifi_toggle(d);
        if(d->wifi.open){
            int x=wifi_x(d),y=wifi_y(d);
            if(hit(d->mx,d->my,x+WIFI_PANEL_W-32,y+8,24,22))return wifi_toggle(d);
            if(d->wifi.state!=DESKTOP_WIFI_ABSENT&&hit(d->mx,d->my,x+WIFI_PANEL_W-108,y+8,68,22))
                return DESKTOP_WIFI_POWER;
            if(d->wifi.disabled){
                if(hit(d->mx,d->my,x,y,WIFI_PANEL_W,WIFI_PANEL_H))return DESKTOP_NONE;
                d->wifi.open=0;return DESKTOP_WIFI_CLOSE;
            }
            if(hit(d->mx,d->my,x+WIFI_PANEL_W-82,y+41,66,24)){
                if(d->wifi.state==DESKTOP_WIFI_SCANNING)return wifi_toggle(d);
                return d->wifi.state==DESKTOP_WIFI_RESULTS?DESKTOP_NONE:DESKTOP_WIFI_SCAN;
            }
            if(d->wifi.state==DESKTOP_WIFI_RESULTS&&d->wifi.results.count>1&&hit(d->mx,d->my,x+WIFI_PANEL_W-70,y+115,26,19)){wifi_scroll(d,-1);return DESKTOP_REDRAW;}
            if(d->wifi.state==DESKTOP_WIFI_RESULTS&&d->wifi.results.count>1&&hit(d->mx,d->my,x+WIFI_PANEL_W-40,y+115,26,19)){wifi_scroll(d,1);return DESKTOP_REDRAW;}
            if(wifi_password_eligible(d)&&hit(d->mx,d->my,x+214,y+285,84,19))return wifi_password_open(d);
            if(d->wifi.state==DESKTOP_WIFI_RESULTS&&hit(d->mx,d->my,x+17,y+140,WIFI_PANEL_W-34,WIFI_ROWS*28)){
                unsigned at=d->wifi.offset+(unsigned)(d->my-y-140)/28;
                if(at<d->wifi.results.count){wifi_select(d,(int)at);return DESKTOP_REDRAW;}
            }
            if(hit(d->mx,d->my,x,y,WIFI_PANEL_W,WIFI_PANEL_H))return DESKTOP_NONE;
            d->wifi.open=0;return DESKTOP_WIFI_CLOSE;
        }
        if(hit(d->mx,d->my,8,bar+5,86,26)){d->menu=!d->menu;return DESKTOP_START;}
        if(d->menu){
            for(int i=0;i<DESKTOP_APPS;i++)if(hit(d->mx,d->my,13,bar-MENU_H+34+i*31,220,29))return open_window(d,i);
            if(hit(d->mx,d->my,13,bar-MENU_H+227,220,27))return DESKTOP_QUIT;
            d->menu=0;return DESKTOP_START;
        }
        if(d->my>=bar){
            if(hit(d->mx,d->my,d->w-28,bar+5,22,26))return show_desktop(d);
            if(hit(d->mx,d->my,d->w-104,bar+5,72,26)){d->device_tab=0;return open_window(d,0);}
            for(int i=0;i<DESKTOP_APPS;i++)if(d->windows[i].open&&hit(d->mx,d->my,102+i*task_step(d),bar+5,task_step(d)-4,26))return task_click(d,i);
            return moved?DESKTOP_CURSOR:DESKTOP_NONE;
        }
        for(int i=DESKTOP_APPS-1;i>=0;i--){
            int id=d->z[i];struct desktop_window *v=&d->windows[id];
            if(!visible(v)||!hit(d->mx,d->my,v->x,v->y,v->w,v->h))continue;
            focus(d,id);
            if(hit(d->mx,d->my,v->x+v->w-34,v->y+6,25,24)){close_window(d,id);return DESKTOP_CLOSED;}
            if(hit(d->mx,d->my,v->x+v->w-94,v->y+6,25,24))return minimize_window(d,id);
            if(hit(d->mx,d->my,v->x+v->w-64,v->y+6,25,24))return toggle_maximize(d,id);
            if(d->my<v->y+36&&!v->maximized){d->drag=id;d->dx=d->mx-v->x;d->dy=d->my-v->y;return DESKTOP_REDRAW;}
            if(id==DESKTOP_BROWSER){
                if(hit(d->mx,d->my,v->x+v->w-122,v->y+44,48,26))return DESKTOP_BROWSER_GO;
                if(hit(d->mx,d->my,v->x+v->w-66,v->y+44,50,26))return DESKTOP_BROWSER_STOP;
                if(hit(d->mx,d->my,v->x+v->w-88,v->y+91,32,20)){browser_scroll(d,-1);return DESKTOP_REDRAW;}
                if(hit(d->mx,d->my,v->x+v->w-50,v->y+91,34,20)){browser_scroll(d,1);return DESKTOP_REDRAW;}
                return DESKTOP_REDRAW;
            }
            if(id==0){
                if(hit(d->mx,d->my,v->x+18,v->y+43,110,24)){d->device_tab=0;return DESKTOP_OVERVIEW;}
                if(hit(d->mx,d->my,v->x+136,v->y+43,120,24)){d->device_tab=1;return DESKTOP_DEVICES;}
                if(d->device_tab&&hit(d->mx,d->my,v->x+v->w-116,v->y+43,44,24)){device_scroll(d,-1);return DESKTOP_REDRAW;}
                if(d->device_tab&&hit(d->mx,d->my,v->x+v->w-66,v->y+43,48,24)){device_scroll(d,1);return DESKTOP_REDRAW;}
            }
            if(id==2){
                int cell=(v->w-64)/3;
                for(int k=0;k<3;k++)if(hit(d->mx,d->my,v->x+18+k*(cell+13),v->y+77,cell,72)){
                    d->wallpaper=k;return DESKTOP_WALLPAPER;
                }
                for(int k=0;k<3;k++)if(hit(d->mx,d->my,v->x+18+k*(cell+13),v->y+190,cell,27)){
                    d->pointer_speed=k+1;return DESKTOP_SPEED;
                }
                for(int k=0;k<3;k++)if(hit(d->mx,d->my,v->x+18+k*(cell+13),v->y+235,cell,25))
                    return change_scale(d,100+(unsigned)k*25);
            }
            if(id==4&&d->storage){
                if(hit(d->mx,d->my,v->x+18,v->y+64,70,23))return DESKTOP_STORAGE_BACK;
                if(hit(d->mx,d->my,v->x+v->w-116,v->y+64,44,23)){storage_scroll(d,-1);return DESKTOP_REDRAW;}
                if(hit(d->mx,d->my,v->x+v->w-66,v->y+64,48,23)){storage_scroll(d,1);return DESKTOP_REDRAW;}
                if(d->storage->mode==ST_PREVIEW){
                    if(package_available(d->storage)&&hit(d->mx,d->my,v->x+96,v->y+64,136,23))return import_package(d);
                }else{
                    if(hit(d->mx,d->my,v->x+96,v->y+64,110,23))return DESKTOP_STORAGE_SCAN;
                    if(hit(d->mx,d->my,v->x+214,v->y+64,110,23))return DESKTOP_STORAGE_USB;
                    for(unsigned k=0;k<storage_visible(d)&&d->storage->offset+k<d->storage->count;k++)
                        if(hit(d->mx,d->my,v->x+18,v->y+98+(int)k*24,v->w-36,22)){
                            d->storage->selected=d->storage->offset+k;return DESKTOP_STORAGE_ENTRY;
                        }
                }
            }
            if(id==3){
                if(d->app_store_page){
                    if(hit(d->mx,d->my,v->x+18,v->y+64,74,24)){d->app_store_page=0;return DESKTOP_REDRAW;}
                    if(hit(d->mx,d->my,v->x+100,v->y+64,126,24))return DESKTOP_APP_STORE_DISK;
                    if(hit(d->mx,d->my,v->x+234,v->y+64,130,24))return DESKTOP_APP_STORE_PART;
                    if(hit(d->mx,d->my,v->x+18,v->y+146,158,26))return DESKTOP_APP_STORE_LOAD;
                    if(hit(d->mx,d->my,v->x+184,v->y+146,158,26))return DESKTOP_APP_STORE_SAVE;
                    return DESKTOP_REDRAW;
                }
                if(d->app_view){
                    if(hit(d->mx,d->my,v->x+18,v->y+65,80,24)){d->app_view=0;return DESKTOP_REDRAW;}
                    if(hit(d->mx,d->my,v->x+18,v->y+v->h-38,144,26)&&app_increment(d->apps,(unsigned)d->app_selected))
                        return DESKTOP_APP_INCREMENT;
                }else{
                    if(hit(d->mx,d->my,v->x+18,v->y+64,138,25))return install_demo(d);
                    if(hit(d->mx,d->my,v->x+164,v->y+64,138,25))return open_app_store(d);
                    if(hit(d->mx,d->my,v->x+v->w-145,v->y+64,127,25))return remove_app(d);
                    for(int k=0;k<APP_LIMIT;k++)if(hit(d->mx,d->my,v->x+18,v->y+98+k*30,v->w-36,26))return launch_app(d,k);
                }
            }
            return DESKTOP_REDRAW;
        }
        for(int i=0;i<DESKTOP_APPS;i++)if(hit(d->mx,d->my,8,46+i*launcher_step(d),70,launcher_step(d)-3))return open_window(d,i);
    }
    return moved?DESKTOP_CURSOR:DESKTOP_NONE;
}
