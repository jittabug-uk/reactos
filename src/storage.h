#ifndef NINJA_STORAGE_H
#define NINJA_STORAGE_H
#include <stdint.h>
#define STORAGE_ROWS 256
#define STORAGE_NAME 42
#define STORAGE_PREVIEW 1024
enum storage_kind {ST_DRIVES,ST_VOLUMES,ST_FILES,ST_PREVIEW};
struct storage_row {
    char name[STORAGE_NAME];
    uint64_t id,bytes;
    int directory;
};
struct storage_view {
    enum storage_kind mode;
    unsigned count,selected,offset;
    struct storage_row rows[STORAGE_ROWS];
    char message[80],title[STORAGE_NAME];
    uint8_t preview[STORAGE_PREVIEW];
    unsigned preview_len,preview_line;
    uint64_t preview_size;
    int usb_available;
};
void storage_init(struct storage_view *);
int storage_drives(struct storage_view *,int scan_usb);
int storage_open(struct storage_view *,unsigned);
int storage_back(struct storage_view *);
#endif
