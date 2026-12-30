#ifndef NINJA_DESKTOP_H
#define NINJA_DESKTOP_H
#include <stdint.h>
#include "apps.h"
#include "rtc.h"
#include "storage.h"
#include "pci.h"
#include "browser.h"
#include "ar9287-scan.h"
#define DESKTOP_PCI_LIMIT 256
#define DESKTOP_APPS 6
#define DESKTOP_BROWSER 5
#define DESKTOP_W 1024
#define DESKTOP_H 768
#define DESKTOP_KEY_UP 128
#define DESKTOP_KEY_DOWN 129
#define DESKTOP_KEY_LEFT 130
#define DESKTOP_KEY_RIGHT 131
#define DESKTOP_KEY_F1 132
#define DESKTOP_KEY_F2 133
#define DESKTOP_KEY_F3 134
#define DESKTOP_KEY_F4 135
#define DESKTOP_KEY_F5 136
#define DESKTOP_KEY_F6 137
#define DESKTOP_KEY_F7 138
#define DESKTOP_KEY_F8 139
#define DESKTOP_KEY_F9 140
#define DESKTOP_KEY_F10 141
#define DESKTOP_KEY_F11 142
#define DESKTOP_KEY_F12 143
enum desktop_event {DESKTOP_NONE,DESKTOP_REDRAW,DESKTOP_SYSTEM,DESKTOP_NOTES,
 DESKTOP_APPEARANCE,DESKTOP_MOVED,DESKTOP_CLOSED,DESKTOP_WALLPAPER,DESKTOP_QUIT,DESKTOP_CURSOR,DESKTOP_SPEED,DESKTOP_START,DESKTOP_APPS_OPEN,DESKTOP_APP_INSTALLED,
 DESKTOP_APP_OPEN,DESKTOP_APP_REMOVED,DESKTOP_APP_REFUSED,DESKTOP_APP_INCREMENT,DESKTOP_STORAGE_OPEN,DESKTOP_STORAGE_SCAN,DESKTOP_STORAGE_USB,DESKTOP_STORAGE_ENTRY,DESKTOP_STORAGE_BACK,DESKTOP_MINIMIZED,DESKTOP_MAXIMIZED,DESKTOP_RESTORED,DESKTOP_SHOW_DESKTOP,DESKTOP_RESTORE_DESKTOP,DESKTOP_DEVICES,DESKTOP_OVERVIEW,DESKTOP_APP_IMPORTED,DESKTOP_IMPORT_REFUSED,DESKTOP_APP_STORE_OPEN,DESKTOP_APP_STORE_DISK,DESKTOP_APP_STORE_PART,
 DESKTOP_APP_STORE_LOAD,DESKTOP_APP_STORE_SAVE,DESKTOP_APP_STORE_CONFIRM,DESKTOP_APP_STORE_CANCEL,
 DESKTOP_SCALE_CHANGED,DESKTOP_SCALE_REFUSED,DESKTOP_BROWSER_OPEN,DESKTOP_BROWSER_GO,DESKTOP_BROWSER_STOP,DESKTOP_WIFI_OPEN,DESKTOP_WIFI_CLOSE,DESKTOP_WIFI_SCAN,DESKTOP_WIFI_POWER};
struct desktop_rect {unsigned x,y,w,h;};
struct desktop_window {int x,y,w,h,open,minimized,maximized,rx,ry,rw,rh;};
enum desktop_wifi_state {
    DESKTOP_WIFI_ABSENT,DESKTOP_WIFI_NO_ROM,DESKTOP_WIFI_RADIO_OFF,
    DESKTOP_WIFI_RADIO_UNKNOWN,DESKTOP_WIFI_BACKEND_PENDING,
    DESKTOP_WIFI_SCANNING,DESKTOP_WIFI_RESULTS,DESKTOP_WIFI_RESET_READY,
    DESKTOP_WIFI_RESET_REFUSED,DESKTOP_WIFI_INI_READY,DESKTOP_WIFI_INI_REFUSED,DESKTOP_WIFI_FAILED
};
#define DESKTOP_WIFI_PASSWORD_MAX 64u
enum desktop_wifi_password_state {
    WIFI_PASSWORD_CLOSED, WIFI_PASSWORD_EDIT, WIFI_PASSWORD_LENGTH,
    WIFI_PASSWORD_HEX, WIFI_PASSWORD_OVERFLOW, WIFI_PASSWORD_FORMAT_OK
};
struct desktop_wifi_password {
    enum desktop_wifi_password_state state;
    unsigned length;
    uint8_t bytes[DESKTOP_WIFI_PASSWORD_MAX];
};
/* A snapshot of verified driver state; no widget manipulates hardware.
 * Only a completed, isolated survey may be published as RESULTS. */
struct desktop_wifi {
    enum desktop_wifi_state state;
    enum ar9287_radio_state radio;
    unsigned candidates,offset,completed,channel;
    int selected;
    struct ar9287_scan_result results;
    struct ar9287_reset_trace reset;
    struct ar9287_ini_trace ini;
    struct ar9287_phy_trace phy;
    struct ar9287_rx_trace rx;
    struct desktop_wifi_password password;
    int open,disabled; /* software policy, not a hardware RF switch */
};
struct desktop {
    int w,h,mx,my,active,drag,dx,dy,buttons,wallpaper,pointer_speed;
    unsigned ui_scale;
    int z[DESKTOP_APPS];
    int menu,clock_valid,clock_hour,clock_minute,app_selected,app_view;
    struct browser browser;
    struct desktop_wifi wifi;
    unsigned network_state;
    uint8_t network_ip[4];
    int app_store_page,app_store_confirm;
    unsigned app_store_disk,app_store_part,app_store_count;
    char app_store_model[41],app_store_message[65];
    struct app_catalog *apps;
    struct storage_view *storage;
    struct desktop_window windows[DESKTOP_APPS];
    unsigned note_len,free_mib,pci_devices;
    unsigned pci_count,pci_offset,device_tab,hidden_mask,fb_w,fb_h;
    struct pci_device pci[DESKTOP_PCI_LIMIT];
    char notes[513],vendor[13];
};
int desktop_init(struct desktop *d,unsigned width,unsigned height,unsigned mem,unsigned pci,const char *vendor);
int desktop_set_network(struct desktop *,unsigned,const uint8_t [4]);
unsigned desktop_wifi_signal_bars(uint8_t raw);
void desktop_wifi_password_clear(struct desktop *);
int desktop_set_wifi_disabled(struct desktop *,int);
int desktop_set_wifi_radio(struct desktop *,enum ar9287_radio_state);
int desktop_set_wifi(struct desktop *,enum desktop_wifi_state,unsigned,
                     const struct ar9287_scan_result *);
int desktop_set_clock(struct desktop *,int,const struct rtc_time *);
const uint32_t *desktop_render(const struct desktop *d);
/* Restore the old cursor's saved pixels and paint the new cursor.
 * Valid only after desktop_render, with the rest of the scene unchanged.
 * Returns the canvas and two clipped dirty rectangles, or NULL on mismatch. */
const uint32_t *desktop_cursor_update(const struct desktop *d,struct desktop_rect dirty[2]);
enum desktop_event desktop_key(struct desktop *d,int key);
enum desktop_event desktop_mouse(struct desktop *d,int dx,int dy,unsigned buttons);
#endif

