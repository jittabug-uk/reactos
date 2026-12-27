#ifndef NINJA_FATREAD_H
#define NINJA_FATREAD_H
#include "partition.h"
#define FATREAD_LIMIT 256
#define FATREAD_PREVIEW 1024
struct fatread {
    sector_read_fn read;void *ctx;
    uint64_t sectors,fat,data;
    uint32_t clusters,root,spc,fat_size;
};
typedef void (*fatread_entry_fn)(void *,uint32_t,int,uint32_t,const char *);
int fatread_open(struct fatread *,sector_read_fn,void *,uint64_t);
int fatread_list(struct fatread *,uint32_t,fatread_entry_fn,void *,unsigned *);
int fatread_preview(struct fatread *,uint32_t,uint32_t,uint8_t[FATREAD_PREVIEW],unsigned *);
#endif
