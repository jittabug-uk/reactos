#ifndef NINJA_DESKTOP_H
#define NINJA_DESKTOP_H
#include <stdint.h>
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
enum desktop_event {DESKTOP_NONE,DESKTOP_REDRAW,DESKTOP_SYSTEM,DESKTOP_NOTES,
 DESKTOP_APPEARANCE,DESKTOP_MOVED,DESKTOP_CLOSED,DESKTOP_WALLPAPER,DESKTOP_QUIT};
struct desktop_window {int x,y,w,h,open;};
struct desktop {
    int w,h,mx,my,active,drag,dx,dy,buttons,wallpaper;
    int z[3];
    struct desktop_window windows[3];
    unsigned note_len,free_mib,pci_devices;
    char notes[513],vendor[13];
};
int desktop_init(struct desktop *d,unsigned width,unsigned height,unsigned mem,unsigned pci,const char *vendor);
const uint32_t *desktop_render(const struct desktop *d);
enum desktop_event desktop_key(struct desktop *d,int key);
enum desktop_event desktop_mouse(struct desktop *d,int dx,int dy,unsigned buttons);
#endif
