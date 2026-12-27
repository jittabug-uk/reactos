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
 DESKTOP_APPEARANCE,DESKTOP_MOVED,DESKTOP_CLOSED,DESKTOP_WALLPAPER,DESKTOP_QUIT,DESKTOP_CURSOR,DESKTOP_SPEED};
struct desktop_rect {unsigned x,y,w,h;};
struct desktop_window {int x,y,w,h,open;};
struct desktop {
    int w,h,mx,my,active,drag,dx,dy,buttons,wallpaper,pointer_speed;
    int z[3];
    struct desktop_window windows[3];
    unsigned note_len,free_mib,pci_devices;
    char notes[513],vendor[13];
};
int desktop_init(struct desktop *d,unsigned width,unsigned height,unsigned mem,unsigned pci,const char *vendor);
const uint32_t *desktop_render(const struct desktop *d);
/* Restore the old cursor's saved pixels and paint the new cursor.
 * Valid only after desktop_render, with the rest of the scene unchanged.
 * Returns the canvas and two clipped dirty rectangles, or NULL on mismatch. */
const uint32_t *desktop_cursor_update(const struct desktop *d,struct desktop_rect dirty[2]);
enum desktop_event desktop_key(struct desktop *d,int key);
enum desktop_event desktop_mouse(struct desktop *d,int dx,int dy,unsigned buttons);
#endif
