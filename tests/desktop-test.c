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
static void password_bytes_clear(const struct desktop *d){
    assert(!d->wifi.password.length);
    for(unsigned i=0;i<DESKTOP_WIFI_PASSWORD_MAX;i++)assert(!d->wifi.password.bytes[i]);
}
static void type_test_key(struct desktop *d,const char *test){
    while(*test)assert(desktop_key(d,(unsigned char)*test++)==DESKTOP_REDRAW);
}
static void password_tests(struct desktop *d){
    assert(d->wifi.open&&d->wifi.selected>=0);
    const int x=d->w-320,y=d->h-388,selected=d->wifi.selected;
    struct desktop_wifi_password *p=&d->wifi.password;
    assert(point(d,x+245,y+294,1)==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_EDIT);
    point(d,d->mx,d->my,0);
    type_test_key(d,"Sample-Key!1");
    assert(p->length==12);
    const uint32_t *a=desktop_render(d);
    static uint32_t mask_image[DESKTOP_W*DESKTOP_H];
    memcpy(mask_image,a,(size_t)d->w*d->h*sizeof(*a));
    capture(d,"build/desktop-wifi-password.ppm");
    assert(desktop_key(d,27)==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_CLOSED);
    password_bytes_clear(d);
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW);
    type_test_key(d,"Different!23");
    assert(p->length==12&&!memcmp(mask_image,desktop_render(d),(size_t)d->w*d->h*sizeof(*a)));
    assert(desktop_key(d,DESKTOP_KEY_F12)==DESKTOP_NONE&&!d->windows[DESKTOP_BROWSER].open);
    assert(desktop_key(d,DESKTOP_KEY_DOWN)==DESKTOP_NONE&&d->wifi.selected==selected);
    assert(desktop_key(d,'\b')==DESKTOP_REDRAW&&p->length==11&&!p->bytes[11]);
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_FORMAT_OK);
    password_bytes_clear(d);
    capture(d,"build/desktop-wifi-password-checked.ppm");
    type_test_key(d,"1234567");
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_LENGTH);
    password_bytes_clear(d);
    type_test_key(d,"12345678");
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_FORMAT_OK);
    password_bytes_clear(d);
    for(unsigned i=0;i<63;i++)desktop_key(d,'?');
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_FORMAT_OK);
    password_bytes_clear(d);
    for(unsigned i=0;i<64;i++)desktop_key(d,"aB09"[i%4]);
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_FORMAT_OK);
    password_bytes_clear(d);
    for(unsigned i=0;i<64;i++)desktop_key(d,'Z');
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_HEX);
    password_bytes_clear(d);
    for(unsigned i=0;i<65;i++)desktop_key(d,'a');
    assert(p->length==64&&p->state==WIFI_PASSWORD_OVERFLOW);
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_OVERFLOW);
    password_bytes_clear(d);
    for(unsigned i=0;i<65;i++)desktop_key(d,'a');
    assert(desktop_key(d,'\b')==DESKTOP_REDRAW&&p->length==63&&!p->bytes[63]);
    assert(point(d,x+75,y+267,1)==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_FORMAT_OK);
    point(d,d->mx,d->my,0);password_bytes_clear(d);
    type_test_key(d,"test-secret");
    assert(point(d,x+222,y+267,1)==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_CLOSED);
    point(d,d->mx,d->my,0);password_bytes_clear(d);
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW);
    type_test_key(d,"test-secret");
    assert(desktop_key(d,DESKTOP_KEY_F4)==DESKTOP_REDRAW&&d->wifi.open&&p->state==WIFI_PASSWORD_CLOSED);
    password_bytes_clear(d);
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW);
    type_test_key(d,"test-secret");
    assert(point(d,0,0,1)==DESKTOP_REDRAW&&p->state==WIFI_PASSWORD_CLOSED);
    point(d,d->mx,d->my,0);password_bytes_clear(d);
    assert(desktop_key(d,'\n')==DESKTOP_REDRAW);
    type_test_key(d,"test-secret");
    desktop_wifi_password_clear(d);password_bytes_clear(d);
    assert(p->state==WIFI_PASSWORD_CLOSED);
}
static uint64_t glyph_signature(char c){
    uint64_t sig=0;
    for(unsigned r=0;r<7;r++){
        unsigned row=console_glyph_row(c,r);assert(row<32);
        sig=(sig<<5)|row;
    }
    assert(!console_glyph_row(c,7));
    return sig;
}
static void punctuation_tests(void){
    /* All 32 printable ASCII punctuation characters. Each must have
     * a nonempty, distinct glyph, especially versus literal '?'. */
    const char symbols[]="!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
    assert(strlen(symbols)==32);
    for(unsigned i=0;i<32;i++){
        uint64_t sig=glyph_signature(symbols[i]);
        assert(sig);
        for(unsigned j=0;j<i;j++)assert(sig!=glyph_signature(symbols[j]));
        if(symbols[i]!='?')assert(sig!=glyph_signature('?'));
    }
    assert(!glyph_signature(' '));
    puts("PASS: all 32 printable ASCII punctuation glyphs distinct, no question-mark substitutions");
}
static unsigned wifi_slash_pixels(struct desktop *d){
    const uint32_t *pixels=desktop_render(d);
    unsigned n=0;
    for(int y=d->h-26;y<d->h-8;y++)
        for(int x=d->w-131;x<d->w-113;x++)
            n+=pixels[y*d->w+x]==0x923948;
    return n;
}
static void wifi_indicator_tests(struct desktop *d){
    assert(desktop_set_wifi(d,DESKTOP_WIFI_BACKEND_PENDING,13,0));
    assert(desktop_set_wifi_radio(d,AR_RADIO_OFF)&&wifi_slash_pixels(d)>0);
    assert(desktop_set_wifi_radio(d,AR_RADIO_ON)&&!wifi_slash_pixels(d));
    assert(d->wifi.state==DESKTOP_WIFI_BACKEND_PENDING);
    assert(!desktop_set_wifi_radio(d,AR_RADIO_ON));
    assert(!desktop_set_wifi_radio(d,(enum ar9287_radio_state)4));
    assert(desktop_set_wifi_radio(d,AR_RADIO_UNKNOWN)&&!wifi_slash_pixels(d));
    assert(desktop_set_wifi(d,DESKTOP_WIFI_FAILED,13,0));
    assert(desktop_set_wifi_radio(d,AR_RADIO_ON)&&!wifi_slash_pixels(d));
    assert(desktop_set_wifi_radio(d,AR_RADIO_OFF)&&wifi_slash_pixels(d)>0);
    assert(desktop_set_wifi(d,DESKTOP_WIFI_ABSENT,0,0)&&wifi_slash_pixels(d)>0);
    assert(desktop_set_wifi(d,DESKTOP_WIFI_BACKEND_PENDING,13,0));
    assert(desktop_set_wifi_radio(d,AR_RADIO_ON));
    d->wifi.open=1;
    assert(desktop_key(d,'t')==DESKTOP_WIFI_POWER);
    assert(desktop_set_wifi_disabled(d,1)&&wifi_slash_pixels(d)>0);
    assert(d->wifi.radio==AR_RADIO_ON&&d->wifi.state==DESKTOP_WIFI_BACKEND_PENDING);
    assert(desktop_key(d,'\n')==DESKTOP_NONE&&desktop_key(d,'r')==DESKTOP_NONE);
    int speed=d->pointer_speed,mx=d->mx,my=d->my;d->pointer_speed=1;
    assert(point(d,d->w-320+260,d->h-388+52,1)==DESKTOP_NONE);
    point(d,d->mx,d->my,0);
    assert(point(d,d->w-320+240,d->h-388+18,1)==DESKTOP_WIFI_POWER);
    point(d,d->mx,d->my,0);
    point(d,mx,my,0);d->pointer_speed=speed;
    assert(desktop_set_wifi_disabled(d,0)&&!wifi_slash_pixels(d));
    assert(desktop_key(d,'\n')==DESKTOP_WIFI_SCAN);
    assert(desktop_key(d,27)==DESKTOP_WIFI_CLOSE);
    assert(desktop_set_wifi(d,DESKTOP_WIFI_ABSENT,0,0));
    /* Glyph is not rendered as the fallback question mark. */
    assert(console_glyph_row('@',2)==23&&console_glyph_row('@',2)!=console_glyph_row('?',2));
    puts("PASS: Wi-Fi slash follows software policy or confirmed radio off, not connection or scan failure");
}
int main(void){
    punctuation_tests();
    struct rtc_time t;
    assert(rtc_decode(2,0x23,0x59,0x58,&t)&&t.hour==23&&t.minute==59&&t.second==58);
    assert(rtc_decode(0,0x12,0,0,&t)&&t.hour==0);
    assert(rtc_decode(0,0x92,0,0,&t)&&t.hour==12);
    assert(rtc_decode(4,0x81,59,59,&t)&&t.hour==13);
    assert(rtc_decode(6,23,59,59,&t)&&t.hour==23);
    assert(!rtc_decode(2,0x2a,0,0,&t)&&!rtc_decode(6,24,0,0,&t)&&!rtc_decode(0,0,0,0,&t));
    assert(!rtc_decode(2,0x12,0x60,0,&t)&&!rtc_decode(255,0,0,0,&t));
    struct app_catalog catalog={0};
    static const uint8_t card[]="NINJAAPP1\nCARD\nSample Card\nTest package.\n";
    static const uint8_t duplicate[]="NINJAAPP1\nCARD\nSAMPLE CARD\nAnother body.\n";
    static const uint8_t bad[]="NINJAAPP1\nEXEC\nBAD\nCode\n";
    assert(app_install(&catalog,bad,sizeof(bad)-1)==-1);
    assert(app_install(&catalog,card,sizeof(card)-2)==-1);
    assert(app_install(&catalog,card,APP_PACKAGE_MAX+1)==-1);
    assert(app_install(&catalog,card,sizeof(card)-1)==0);
    assert(app_install(&catalog,duplicate,sizeof(duplicate)-1)==-1);
    assert(app_remove(&catalog,0));
    struct desktop d;
    assert(!desktop_init(&d,320,200,0,0,""));
    assert(desktop_init(&d,1024,768,3930,18,"GenuineIntel"));
    assert(d.active==-1&&d.pointer_speed==2);
    wifi_indicator_tests(&d);
    t=(struct rtc_time){12,34,56};
    assert(desktop_set_clock(&d,1,&t)&&!desktop_set_clock(&d,1,&t));
    const uint8_t leased_ip[4]={192,168,0,123};
    assert(desktop_set_network(&d,1,leased_ip)&&d.network_ip[0]==0);
    assert(desktop_set_network(&d,2,leased_ip)&&!memcmp(d.network_ip,leased_ip,4));
    assert(!desktop_set_network(&d,2,leased_ip));
    assert(desktop_set_network(&d,0,NULL)&&d.network_ip[0]==0&&d.network_ip[3]==0);
    d.apps=&catalog;
    desktop_render(&d);
    int mx=d.mx,my=d.my;
    assert(desktop_mouse(&d,1,-2,0)==DESKTOP_CURSOR&&d.mx==mx+2&&d.my==my-4);
    struct desktop_rect dirty[2];
    const uint32_t *fast=desktop_cursor_update(&d,dirty);
    static uint32_t expected[DESKTOP_W*DESKTOP_H];
    assert(fast&&dirty[0].x==(unsigned)mx&&dirty[0].y==(unsigned)my);
    assert(dirty[1].x==(unsigned)d.mx&&dirty[1].y==(unsigned)d.my);
    assert(dirty[0].w*dirty[0].h+dirty[1].w*dirty[1].h<=324);
    memcpy(expected,fast,sizeof(expected));
    assert(!memcmp(expected,desktop_render(&d),sizeof(expected)));
    /* Overlapping cursor bounds, corners and repeated displacement. */
    const int edge[][2]={{1,1},{-1024,-768},{1024,768},{-3,-5},{-200,-100}};
    for(unsigned i=0;i<sizeof(edge)/sizeof(edge[0]);i++){
        assert(desktop_mouse(&d,edge[i][0],edge[i][1],0)==DESKTOP_CURSOR);
        fast=desktop_cursor_update(&d,dirty);assert(fast);
        for(unsigned j=0;j<2;j++)assert(dirty[j].x+dirty[j].w<=1024&&dirty[j].y+dirty[j].h<=768);
        memcpy(expected,fast,sizeof(expected));
        assert(!memcmp(expected,desktop_render(&d),sizeof(expected)));
    }
    assert(desktop_key(&d,DESKTOP_KEY_F3)==DESKTOP_APPEARANCE);
    assert(desktop_key(&d,'6')==DESKTOP_SPEED&&d.pointer_speed==3);
    mx=d.mx;assert(desktop_mouse(&d,1,0,0)==DESKTOP_CURSOR&&d.mx==mx+3);
    assert(desktop_key(&d,'4')==DESKTOP_SPEED&&d.pointer_speed==1);
    assert(desktop_key(&d,DESKTOP_KEY_F5)==DESKTOP_CLOSED);
    point(&d,512,384,0);
    capture(&d,"build/desktop-preview.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_F1)==DESKTOP_SYSTEM&&d.windows[0].open);
    d.pci_count=18;
    for(unsigned i=0;i<d.pci_count;i++)d.pci[i]=(struct pci_device){
        .vendor=0x8086,.device_id=(uint16_t)(0x1000+i),.bus=0,.slot=(uint8_t)i,
        .class_code=(uint8_t)(i%3+1),.subclass=0,.interface=0
    };
    assert(desktop_key(&d,'d')==DESKTOP_DEVICES&&d.device_tab);
    for(unsigned i=0;i<100;i++)assert(desktop_key(&d,DESKTOP_KEY_DOWN)==DESKTOP_REDRAW);
    assert(d.pci_offset==d.pci_count-(unsigned)(d.windows[0].h-116)/20);
    unsigned offset=d.pci_offset;
    assert(point(&d,d.windows[0].x+d.windows[0].w-99,d.windows[0].y+53,1)==DESKTOP_REDRAW&&d.pci_offset==offset-1);
    point(&d,d.mx,d.my,0);
    assert(point(&d,d.windows[0].x+d.windows[0].w-45,d.windows[0].y+53,1)==DESKTOP_REDRAW&&d.pci_offset==offset);
    point(&d,d.mx,d.my,0);
    assert(desktop_key(&d,DESKTOP_KEY_F10)==DESKTOP_MAXIMIZED);
    assert(desktop_key(&d,DESKTOP_KEY_F10)==DESKTOP_RESTORED&&d.pci_offset<=d.pci_count);
    capture(&d,"build/desktop-device-manager.ppm");
    assert(desktop_key(&d,'o')==DESKTOP_OVERVIEW&&!d.device_tab);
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
    /* Show Desktop retains z order and restores only previously visible windows. */
    assert(desktop_key(&d,DESKTOP_KEY_F11)==DESKTOP_SHOW_DESKTOP&&d.active==-1&&d.hidden_mask==3);
    assert(d.windows[0].minimized&&d.windows[1].minimized);
    assert(point(&d,d.w-17,d.h-18,1)==DESKTOP_RESTORE_DESKTOP&&d.active==1&&!d.hidden_mask);
    point(&d,d.w-17,d.h-18,0);
    assert(!d.windows[0].minimized&&!d.windows[1].minimized&&!strcmp(d.notes,msg));
    assert(desktop_key(&d,DESKTOP_KEY_F9)==DESKTOP_MINIMIZED);
    assert(desktop_key(&d,DESKTOP_KEY_F11)==DESKTOP_SHOW_DESKTOP&&d.hidden_mask==1);
    assert(desktop_key(&d,DESKTOP_KEY_F11)==DESKTOP_RESTORE_DESKTOP&&d.windows[1].minimized);
    assert(point(&d,d.w-66,d.h-18,1)==DESKTOP_SYSTEM&&d.active==0);point(&d,d.w-66,d.h-18,0);
    assert(desktop_key(&d,DESKTOP_KEY_F2)==DESKTOP_NOTES);
    /* Minimized windows stay open and keep their content. Taskbar clicks
       restore them, including maximized geometry. */
    struct desktop_window *notes=&d.windows[1];
    int nx=notes->x,ny=notes->y,nw=notes->w,nh=notes->h;
    assert(desktop_key(&d,DESKTOP_KEY_F9)==DESKTOP_MINIMIZED);
    assert(notes->open&&notes->minimized&&d.active==0);
    assert(point(&d,205,748,1)==DESKTOP_RESTORED);point(&d,205,748,0);
    assert(d.active==1&&!notes->minimized&&!strcmp(d.notes,msg));
    assert(point(&d,nx+nw-53,ny+16,1)==DESKTOP_MAXIMIZED);point(&d,0,0,0);
    assert(notes->maximized&&notes->x==4&&notes->y==4&&notes->w==d.w-8&&notes->h==d.h-44);
    assert(desktop_key(&d,DESKTOP_KEY_RIGHT)==DESKTOP_NONE);
    capture(&d,"build/desktop-maximized.ppm");
    assert(point(&d,205,748,1)==DESKTOP_MINIMIZED);point(&d,205,748,0);
    assert(notes->maximized&&notes->minimized);
    assert(point(&d,205,748,1)==DESKTOP_RESTORED);point(&d,205,748,0);
    assert(notes->maximized&&!notes->minimized);
    assert(desktop_key(&d,DESKTOP_KEY_F10)==DESKTOP_RESTORED);
    assert(!notes->maximized&&notes->x==nx&&notes->y==ny&&notes->w==nw&&notes->h==nh);
    assert(!strcmp(d.notes,msg));
    assert(point(&d,nx+nw-83,ny+16,1)==DESKTOP_MINIMIZED);point(&d,0,0,0);
    assert(desktop_key(&d,DESKTOP_KEY_F2)==DESKTOP_NOTES&&!notes->minimized);
    assert(desktop_key(&d,9)==DESKTOP_SYSTEM&&d.active==0);
    assert(desktop_key(&d,9)==DESKTOP_NOTES&&d.active==1);
    assert(desktop_key(&d,DESKTOP_KEY_F3)==DESKTOP_APPEARANCE);
    assert(desktop_key(&d,'2')==DESKTOP_WALLPAPER&&d.wallpaper==1);
    assert(desktop_key(&d,'1')==DESKTOP_WALLPAPER&&d.wallpaper==0);
    struct desktop_window *app=&d.windows[2];
    int cell=(app->w-64)/3;
    assert(point(&d,app->x+18+cell+13+5,app->y+200,1)==DESKTOP_SPEED&&d.pointer_speed==2);
    desktop_mouse(&d,0,0,0);
    capture(&d,"build/desktop-windows.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_F5)==DESKTOP_CLOSED&&!d.windows[2].open);
    d.pointer_speed=1;
    assert(point(&d,20,748,1)==DESKTOP_START&&d.menu);point(&d,20,748,0);
    capture(&d,"build/desktop-start.ppm");
    assert(desktop_key(&d,'4')==DESKTOP_APPS_OPEN&&!d.menu);
    assert(desktop_key(&d,'i')==DESKTOP_APP_INSTALLED);
    assert(desktop_key(&d,'i')==DESKTOP_APP_REFUSED);
    assert(desktop_key(&d,'1')==DESKTOP_APP_OPEN);
    assert(desktop_key(&d,' ')==DESKTOP_APP_INCREMENT&&catalog.entries[0].count==1);
    capture(&d,"build/desktop-app.ppm");
    assert(desktop_key(&d,'b')==DESKTOP_REDRAW);
    assert(desktop_key(&d,'r')==DESKTOP_APP_REMOVED&&!catalog.entries[0].kind);
    assert(desktop_key(&d,'p')==DESKTOP_APP_STORE_OPEN&&d.app_store_page);
    d.app_store_part=2;d.app_store_count=1;
    strcpy(d.app_store_model,"QEMU TEST DISK");
    strcpy(d.app_store_message,"SELECT DATA PARTITION; LOAD OR PREVIEW SAVE.");
    assert(desktop_key(&d,'d')==DESKTOP_APP_STORE_DISK);
    assert(desktop_key(&d,'p')==DESKTOP_APP_STORE_PART);
    assert(desktop_key(&d,'l')==DESKTOP_APP_STORE_LOAD);
    struct desktop_window *store=&d.windows[3];
    assert(point(&d,store->x+200,store->y+158,1)==DESKTOP_APP_STORE_SAVE);
    point(&d,d.mx,d.my,0);
    capture(&d,"build/desktop-app-store.ppm");
    d.app_store_confirm=1;
    capture(&d,"build/desktop-app-save-confirm.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_F4)==DESKTOP_APP_STORE_CANCEL);
    assert(desktop_key(&d,'n')==DESKTOP_APP_STORE_CANCEL);
    assert(desktop_key(&d,'y')==DESKTOP_APP_STORE_CONFIRM);
    assert(point(&d,store->x+35,store->y+190,1)==DESKTOP_APP_STORE_CONFIRM);
    point(&d,d.mx,d.my,0);
    assert(point(&d,store->x+190,store->y+190,1)==DESKTOP_APP_STORE_CANCEL);
    point(&d,d.mx,d.my,0);
    assert(point(&d,20,748,1)==DESKTOP_APP_STORE_CANCEL&&!d.menu);
    point(&d,d.mx,d.my,0);
    d.app_store_confirm=0;
    assert(desktop_key(&d,'b')==DESKTOP_REDRAW&&!d.app_store_page);
    assert(point(&d,120,748,1)==DESKTOP_SYSTEM);point(&d,120,748,0);
    assert(desktop_key(&d,DESKTOP_KEY_F6)==DESKTOP_START&&d.menu);
    assert(desktop_key(&d,27)==DESKTOP_START&&!d.menu);
    static struct storage_view storage;
    d.storage=&storage;
    storage.count=20;storage.mode=ST_FILES;
    strcpy(storage.title,"FILES AND FOLDERS");strcpy(storage.message,"READ ONLY");
    for(unsigned i=0;i<storage.count;i++)strcpy(storage.rows[i].name,"SAMPLE.TXT");
    assert(desktop_key(&d,DESKTOP_KEY_F8)==DESKTOP_STORAGE_OPEN);
    for(unsigned i=0;i<12;i++)assert(desktop_key(&d,DESKTOP_KEY_DOWN)==DESKTOP_REDRAW);
    assert(storage.selected==12&&storage.offset>0);
    assert(desktop_key(&d,'\n')==DESKTOP_STORAGE_ENTRY);
    assert(desktop_key(&d,'u')==DESKTOP_STORAGE_USB);
    assert(desktop_key(&d,'r')==DESKTOP_STORAGE_SCAN);
    assert(desktop_key(&d,'b')==DESKTOP_STORAGE_BACK);
    capture(&d,"build/desktop-storage.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_F10)==DESKTOP_MAXIMIZED);
    for(unsigned i=0;i<7;i++)desktop_key(&d,DESKTOP_KEY_DOWN);
    assert(desktop_key(&d,DESKTOP_KEY_F10)==DESKTOP_RESTORED);
    assert(storage.selected>=storage.offset&&storage.selected<storage.offset+(unsigned)(d.windows[4].h-136)/24);
    /* Complete-file, extension and parser validation before GUI import. */
    storage.mode=ST_PREVIEW;
    storage.preview_line=0;
    strcpy(storage.title,"SAMPLE.TXT");
    for(unsigned i=0;i<32;i++){storage.preview[2*i]=(uint8_t)('A'+i%26);storage.preview[2*i+1]='\n';}
    storage.preview_len=64;storage.preview_size=64;
    assert(desktop_key(&d,DESKTOP_KEY_DOWN)==DESKTOP_REDRAW&&storage.preview_line==1);
    for(unsigned i=0;i<100;i++)desktop_key(&d,DESKTOP_KEY_DOWN);
    assert(storage.preview_line==33-(unsigned)(d.windows[4].h-150)/10);
    capture(&d,"build/desktop-preview-end.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_F10)==DESKTOP_MAXIMIZED&&storage.preview_line==0);
    assert(desktop_key(&d,DESKTOP_KEY_F10)==DESKTOP_RESTORED);
    assert(desktop_key(&d,'i')==DESKTOP_IMPORT_REFUSED&&!catalog.entries[0].kind);
    strcpy(storage.title,"SAMPLE.nap");
    memcpy(storage.preview,card,sizeof(card)-1);
    storage.preview_len=sizeof(card)-1;storage.preview_size=sizeof(card);
    assert(desktop_key(&d,'i')==DESKTOP_IMPORT_REFUSED&&!catalog.entries[0].kind);
    storage.preview_size=storage.preview_len;
    assert(desktop_key(&d,'i')==DESKTOP_APP_IMPORTED&&d.active==3&&d.app_selected==0);
    assert(!strcmp(catalog.entries[0].title,"Sample Card"));
    assert(desktop_key(&d,'1')==DESKTOP_APP_OPEN);
    assert(desktop_key(&d,DESKTOP_KEY_F8)==DESKTOP_STORAGE_OPEN);
    assert(desktop_key(&d,'i')==DESKTOP_IMPORT_REFUSED);
    assert(desktop_key(&d,DESKTOP_KEY_F7)==DESKTOP_APPS_OPEN);
    assert(desktop_key(&d,'b')==DESKTOP_REDRAW);
    assert(desktop_key(&d,'r')==DESKTOP_APP_REMOVED);
    assert(desktop_key(&d,DESKTOP_KEY_F8)==DESKTOP_STORAGE_OPEN);
    /* Import by mouse, then return and reject an arbitrary executable package. */
    assert(point(&d,d.windows[4].x+110,d.windows[4].y+75,1)==DESKTOP_APP_IMPORTED);
    point(&d,d.mx,d.my,0);
    assert(desktop_key(&d,DESKTOP_KEY_F8)==DESKTOP_STORAGE_OPEN);
    memcpy(storage.preview,bad,sizeof(bad)-1);storage.preview_len=sizeof(bad)-1;storage.preview_size=storage.preview_len;
    assert(desktop_key(&d,'i')==DESKTOP_IMPORT_REFUSED);
    assert(!strcmp(catalog.entries[0].title,"Sample Card"));
    assert(desktop_key(&d,27)==DESKTOP_QUIT);
    /* Live UI scale changes reflow windows without resetting native state. */
    assert(desktop_init(&d,1024,768,3930,18,"GenuineIntel"));
    d.apps=&catalog;d.pointer_speed=1;
    assert(desktop_key(&d,DESKTOP_KEY_F2)==DESKTOP_NOTES);
    assert(desktop_key(&d,'n')==DESKTOP_REDRAW);
    assert(desktop_key(&d,DESKTOP_KEY_F10)==DESKTOP_MAXIMIZED);
    assert(desktop_key(&d,DESKTOP_KEY_F9)==DESKTOP_MINIMIZED);
    assert(desktop_key(&d,DESKTOP_KEY_F3)==DESKTOP_APPEARANCE);
    desktop_render(&d);mx=d.mx;my=d.my;
    assert(desktop_key(&d,'8')==DESKTOP_SCALE_CHANGED);
    assert(d.ui_scale==125&&d.w==819&&d.h==614&&d.fb_w==1024&&d.fb_h==768);
    assert(d.mx==mx*819/1024&&d.my==my*614/768&&!desktop_cursor_update(&d,dirty));
    assert(d.windows[1].maximized&&d.windows[1].minimized&&d.windows[1].w==811&&d.windows[1].h==570);
    assert(!strcmp(d.notes,"n")&&d.apps==&catalog);
    capture(&d,"build/desktop-scale-125.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_F2)==DESKTOP_NOTES);
    assert(desktop_key(&d,DESKTOP_KEY_F10)==DESKTOP_RESTORED);
    assert(d.windows[1].x+d.windows[1].w<=d.w-8&&d.windows[1].y+d.windows[1].h<=d.h-44);
    assert(desktop_key(&d,DESKTOP_KEY_F3)==DESKTOP_APPEARANCE);
    app=&d.windows[2];cell=(app->w-64)/3;
    assert(point(&d,app->x+18+2*(cell+13)+8,app->y+245,1)==DESKTOP_SCALE_CHANGED);
    assert(d.ui_scale==150&&d.w==682&&d.h==512);
    point(&d,d.mx,d.my,0);capture(&d,"build/desktop-scale-150.ppm");
    assert(desktop_key(&d,'7')==DESKTOP_SCALE_CHANGED&&d.w==1024&&d.h==768);
    assert(d.ui_scale==100&&!strcmp(d.notes,"n")&&d.windows[1].open);
    assert(desktop_init(&d,1366,768,3930,18,"GenuineIntel"));
    assert(desktop_key(&d,DESKTOP_KEY_F3)==DESKTOP_APPEARANCE);
    assert(desktop_key(&d,'8')==DESKTOP_SCALE_CHANGED&&d.w==819&&d.h==460);
    assert(desktop_key(&d,'9')==DESKTOP_SCALE_REFUSED&&d.ui_scale==125&&d.w==819&&d.h==460);
    assert(desktop_key(&d,'7')==DESKTOP_SCALE_CHANGED&&d.w==1024&&d.h==575);
    /* Check exact clipping for narrow screen and 24-bit reverse channel order. */
    assert(desktop_init(&d,640,400,1000,2,"AuthenticAMD"));
    assert(d.fb_w==640&&d.fb_h==400);
    d.pointer_speed=1;
    assert(point(&d,639-16,382,1)==DESKTOP_SHOW_DESKTOP);point(&d,623,382,0);
    desktop_key(&d,DESKTOP_KEY_F3);
    assert(desktop_key(&d,'8')==DESKTOP_SCALE_REFUSED&&d.ui_scale==100&&d.w==640&&d.h==400);
    assert(desktop_key(&d,'9')==DESKTOP_SCALE_REFUSED&&d.ui_scale==100);
    for(unsigned i=0;i<100;i++)desktop_key(&d,DESKTOP_KEY_RIGHT);
    assert(d.windows[2].x+d.windows[2].w<=d.w);
    assert(desktop_key(&d,DESKTOP_KEY_F7)==DESKTOP_APPS_OPEN);
    assert(desktop_key(&d,'p')==DESKTOP_APP_STORE_OPEN);
    d.app_store_confirm=1;
    capture(&d,"build/desktop-app-save-confirm-640.ppm");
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
    /* Browser is a sixth native window: menu, address edit, explicit go,
       scroll, stop, minimize/restore and narrow display controls. */
    assert(desktop_init(&d,640,400,1000,2,"AuthenticAMD"));d.pointer_speed=1;
    assert(desktop_key(&d,DESKTOP_KEY_F6)==DESKTOP_START);
    assert(desktop_key(&d,'6')==DESKTOP_BROWSER_OPEN&&d.active==DESKTOP_BROWSER);
    const char *url="http://192.168.0.1/Case";
    for(unsigned i=0;url[i];i++)assert(desktop_key(&d,url[i])==DESKTOP_REDRAW);
    assert(!strcmp(d.browser.url,url)&&desktop_key(&d,'\n')==DESKTOP_BROWSER_GO);
    d.browser.state=BROWSER_LOADING;
    assert(desktop_key(&d,'x')==DESKTOP_NONE);
    struct desktop_window *web=&d.windows[DESKTOP_BROWSER];
    assert(point(&d,web->x+web->w-45,web->y+56,1)==DESKTOP_BROWSER_STOP);point(&d,d.mx,d.my,0);
    static const uint8_t doc[]="<h1>Page</h1><p>First line</p><p>Second line</p>";
    assert(browser_extract(BROWSER_MEDIA_HTML,doc,sizeof(doc)-1,&d.browser.page));d.browser.state=BROWSER_READY;
    assert(desktop_key(&d,DESKTOP_KEY_DOWN)==DESKTOP_REDRAW&&d.browser.scroll);
    assert(desktop_key(&d,DESKTOP_KEY_UP)==DESKTOP_REDRAW&&!d.browser.scroll);
    capture(&d,"build/desktop-browser.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_F9)==DESKTOP_MINIMIZED);
    assert(desktop_key(&d,DESKTOP_KEY_F12)==DESKTOP_BROWSER_OPEN);
    assert(d.browser.state==BROWSER_READY&&!strcmp(d.browser.url,url));
    assert(desktop_key(&d,'\b')==DESKTOP_REDRAW&&d.browser.state==BROWSER_HOME);
    assert(desktop_key(&d,DESKTOP_KEY_F5)==DESKTOP_CLOSED&&!web->open);
    /* Native tray popup: no fake networks on a pending/failed scan. */
    assert(desktop_set_wifi(&d,DESKTOP_WIFI_BACKEND_PENDING,11,0));
    assert(point(&d,d.w-122,d.h-18,1)==DESKTOP_WIFI_OPEN&&d.wifi.open);
    point(&d,d.mx,d.my,0);
    assert(desktop_key(&d,'\n')==DESKTOP_WIFI_SCAN&&!d.wifi.results.count);
    capture(&d,"build/desktop-wifi-pending.ppm");
    assert(desktop_key(&d,27)==DESKTOP_WIFI_CLOSE&&!d.wifi.open);
    assert(desktop_key(&d,DESKTOP_KEY_F6)==DESKTOP_START);
    assert(desktop_key(&d,'w')==DESKTOP_WIFI_OPEN);
    /* Synthetic list only in host test; UI never declares an association. */
    struct ar9287_scan_result results={.count=7,.accepted=7};
    for(unsigned i=0;i<results.count;i++){
        struct ar9287_ap *ap=&results.aps[i];ap->bssid[0]=2;ap->bssid[5]=(uint8_t)i;
        ap->channel=(uint8_t)(1+i);ap->rssi=(uint8_t)(27+i);
        ap->security=i%2?AR9287_PRIVACY|AR9287_RSN:0;
        ap->ssid_len=5;memcpy(ap->ssid,"Lab-1",5);ap->ssid[4]=(uint8_t)('1'+i);
    }
    results.aps[2].ssid_len=0;results.aps[3].ssid[0]=0x1b;
    results.aps[0].rssi=128;results.aps[1].rssi=15;results.aps[4].rssi=55;
    results.aps[5].rssi=55;results.aps[5].security=AR9287_PRIVACY|AR9287_RSN|AR9287_WPA;
    results.aps[5].wpa2_psk_ccmp=1;
    results.aps[6].rssi=127;results.aps[6].ssid_len=32;memset(results.aps[6].ssid,'X',32);
    results.saturated=1;
    assert(!desktop_wifi_signal_bars(128)&&!desktop_wifi_signal_bars(255));
    assert(desktop_wifi_signal_bars(0)==1&&desktop_wifi_signal_bars(11)==1&&
        desktop_wifi_signal_bars(12)==2&&desktop_wifi_signal_bars(24)==2&&
        desktop_wifi_signal_bars(25)==3&&desktop_wifi_signal_bars(39)==3&&
        desktop_wifi_signal_bars(40)==4&&desktop_wifi_signal_bars(127)==4);
    assert(desktop_set_wifi(&d,DESKTOP_WIFI_SCANNING,13,0)&&!d.wifi.results.count);
    d.wifi.completed=4;d.wifi.channel=4;
    capture(&d,"build/desktop-wifi-scanning.ppm");
    assert(desktop_set_wifi(&d,DESKTOP_WIFI_RESULTS,11,&results)&&d.wifi.results.count==7);
    assert(d.wifi.completed==11&&d.wifi.selected==0&&d.wifi.results.saturated==1);
    assert(d.wifi.results.aps[0].bssid[5]==6&&d.wifi.results.aps[1].bssid[5]==4&&
        d.wifi.results.aps[2].bssid[5]==5&&d.wifi.results.aps[6].bssid[5]==0);
    assert(results.aps[0].bssid[5]==0); /* source snapshot never reordered */
    assert(desktop_key(&d,'\n')==DESKTOP_NONE);
    capture(&d,"build/desktop-wifi-fixture.ppm");
    assert(desktop_key(&d,DESKTOP_KEY_DOWN)==DESKTOP_REDRAW&&d.wifi.selected==1&&!d.wifi.offset);
    for(unsigned i=0;i<40;i++)desktop_key(&d,DESKTOP_KEY_DOWN);
    assert(d.wifi.offset==2&&d.wifi.selected==6);
    assert(desktop_key(&d,DESKTOP_KEY_UP)==DESKTOP_REDRAW&&d.wifi.selected==5&&d.wifi.offset==2);
    /* Select the first visible row with the mouse; no network connect or RF action. */
    assert(point(&d,d.w-312-8+30,d.h-36-348-4+147,1)==DESKTOP_REDRAW&&d.wifi.selected==2);
    point(&d,d.mx,d.my,0);
    capture(&d,"build/desktop-wifi-selected.ppm");
    password_tests(&d);
    /* Disable revokes password focus and access; cached scan may be
     * viewed again only after software re-enable. */
    assert(desktop_key(&d,'\n')==DESKTOP_REDRAW);
    assert(desktop_key(&d,'@')==DESKTOP_REDRAW&&d.wifi.password.bytes[0]=='@');
    assert(desktop_set_wifi_disabled(&d,1)&&d.wifi.password.state==WIFI_PASSWORD_CLOSED);
    password_bytes_clear(&d);
    assert(d.wifi.results.count==7&&desktop_key(&d,'\n')==DESKTOP_NONE);
    assert(desktop_set_wifi_disabled(&d,0)&&d.wifi.results.count==7);
    assert(desktop_key(&d,'\n')==DESKTOP_REDRAW);
    type_test_key(&d,"test-secret");
    struct ar9287_scan_result invalid_wifi=results;
    invalid_wifi.aps[1]=invalid_wifi.aps[0];assert(!desktop_set_wifi(&d,DESKTOP_WIFI_RESULTS,11,&invalid_wifi));
    assert(d.wifi.password.state==WIFI_PASSWORD_CLOSED);password_bytes_clear(&d);
    invalid_wifi=results;invalid_wifi.aps[0].wpa2_psk_ccmp=1;assert(!desktop_set_wifi(&d,DESKTOP_WIFI_RESULTS,11,&invalid_wifi));
    invalid_wifi=results;invalid_wifi.aps[5].wpa2_psk_ccmp=2;assert(!desktop_set_wifi(&d,DESKTOP_WIFI_RESULTS,11,&invalid_wifi));
    invalid_wifi=results;invalid_wifi.aps[1].security=AR9287_RSN;assert(!desktop_set_wifi(&d,DESKTOP_WIFI_RESULTS,11,&invalid_wifi));
    invalid_wifi=results;invalid_wifi.aps[1].bssid[0]=1;assert(!desktop_set_wifi(&d,DESKTOP_WIFI_RESULTS,11,&invalid_wifi));
    invalid_wifi=results;invalid_wifi.saturated=12;assert(!desktop_set_wifi(&d,DESKTOP_WIFI_RESULTS,11,&invalid_wifi));
    struct desktop compact;
    assert(desktop_init(&compact,640,400,0,0,""));
    assert(desktop_set_wifi(&compact,DESKTOP_WIFI_RESULTS,11,&results));
    compact.wifi.open=1;
    capture(&compact,"build/desktop-wifi-compact.ppm");
    assert(desktop_key(&compact,'\n')==DESKTOP_NONE); /* open AP */
    assert(desktop_key(&compact,DESKTOP_KEY_DOWN)==DESKTOP_REDRAW);
    assert(desktop_key(&compact,DESKTOP_KEY_DOWN)==DESKTOP_REDRAW);
    assert(desktop_key(&compact,'\n')==DESKTOP_REDRAW);
    type_test_key(&compact,"test-secret");
    assert(desktop_set_wifi(&compact,DESKTOP_WIFI_RESULTS,11,&results));
    assert(compact.wifi.password.state==WIFI_PASSWORD_CLOSED);password_bytes_clear(&compact);
    /* Hidden RSN and legacy WPA advertisements are not eligible. */
    struct ar9287_scan_result test=results;test.count=test.accepted=1;test.aps[0]=results.aps[3];
    test.aps[0].ssid_len=0;
    assert(desktop_set_wifi(&compact,DESKTOP_WIFI_RESULTS,11,&test)&&desktop_key(&compact,'\n')==DESKTOP_NONE);
    test.aps[0].ssid_len=5;memset(test.aps[0].ssid,0,5);
    assert(desktop_set_wifi(&compact,DESKTOP_WIFI_RESULTS,11,&test)&&desktop_key(&compact,'\n')==DESKTOP_NONE);
    test.aps[0]=results.aps[3];test.aps[0].security=AR9287_PRIVACY|AR9287_WPA;
    assert(desktop_set_wifi(&compact,DESKTOP_WIFI_RESULTS,11,&test)&&desktop_key(&compact,'\n')==DESKTOP_NONE);
    struct ar9287_scan_result empty={.dropped=32,.saturated=1};
    assert(desktop_set_wifi(&compact,DESKTOP_WIFI_RESULTS,13,&empty)&&compact.wifi.selected==-1&&
        !compact.wifi.results.count&&compact.wifi.completed==13);
    capture(&compact,"build/desktop-wifi-empty.ppm");
    assert(desktop_key(&compact,DESKTOP_KEY_DOWN)==DESKTOP_REDRAW&&compact.wifi.selected==-1);
    assert(desktop_set_wifi(&compact,DESKTOP_WIFI_SCANNING,13,0));
    compact.pointer_speed=1;
    assert(point(&compact,compact.w-320+250,compact.h-388+50,1)==DESKTOP_WIFI_CLOSE&&!compact.wifi.open);
    results.aps[0].ssid_len=33;assert(!desktop_set_wifi(&d,DESKTOP_WIFI_RESULTS,11,&results));
    assert(d.wifi.results.count==7);
    assert(desktop_set_wifi(&d,DESKTOP_WIFI_RESET_READY,13,0)&&!d.wifi.results.count);
    capture(&d,"build/desktop-wifi-reset-ready.ppm");
    assert(desktop_set_wifi(&d,DESKTOP_WIFI_RESET_REFUSED,13,0));
    d.wifi.reset=(struct ar9287_reset_trace){.phase=AR_PREP_PLL,.reg=0x7014,.observed=0x1234,.quarantine=1};
    capture(&d,"build/desktop-wifi-reset-refused.ppm");
    assert(desktop_set_wifi(&d,DESKTOP_WIFI_INI_READY,13,0));
    capture(&d,"build/desktop-wifi-ini-ready.ppm");
    assert(desktop_set_wifi(&d,DESKTOP_WIFI_INI_REFUSED,13,0));
    d.wifi.ini=(struct ar9287_ini_trace){.phase=AR_INI_TABLE,.index=427,.reg=0x4030,.observed=2,.quarantine=1};
    capture(&d,"build/desktop-wifi-ini-refused.ppm");
    assert(desktop_set_wifi(&d,DESKTOP_WIFI_FAILED,11,0)&&!d.wifi.results.count&&!d.wifi.offset);
    assert(!d.wifi.reset.phase&&!d.wifi.reset.reg&&!d.wifi.ini.phase&&d.wifi.selected==-1);
    assert(point(&d,d.w-122,d.h-18,1)==DESKTOP_WIFI_CLOSE&&!d.wifi.open);point(&d,d.mx,d.my,0);
    assert(desktop_key(&d,DESKTOP_KEY_F12)==DESKTOP_BROWSER_OPEN);
    assert(!d.wifi.open&&d.windows[DESKTOP_BROWSER].open);
    puts("PASS: Wi-Fi tray, offline status, scan request, bounded list, scrolling and stale-result clearing");
    puts("PASS: masked Wi-Fi password format preview, validation boundaries, modal focus and credential erasure");
    puts("PASS: RTC decoding, package validation, Start menu, task switching, app install/launch/remove, native desktop, minimize/maximize/restore, retained notes and window state, show desktop, PCI inventory, scrollable file previews, guarded GUI package import and modal catalog save/load controls, dragging, pointer speed, real UI scaling and refusal, bounded saved-under cursor, pixel-exact redraw and framebuffer clipping");
}
