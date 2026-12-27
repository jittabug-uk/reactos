#ifndef NINJA_FAT32_H
#define NINJA_FAT32_H
#include <stdint.h>
#define FAT32_BATCH 128
struct fat32_plan { uint32_t start,total,spc,fat_sectors,clusters,serial; };
struct fat32_ops {
    int (*read)(void *ctx,uint32_t offset,unsigned count,uint8_t *data);
    int (*write)(void *ctx,uint32_t offset,unsigned count,const uint8_t *data);
    int (*flush)(void *ctx);
    void (*progress)(void *ctx,const char *phase);
};
int fat32_plan(uint64_t first,uint64_t sectors,uint32_t serial,struct fat32_plan *p);
/* Quick format selected extent only. No partition table or bootloader writes. */
int fat32_format(const struct fat32_plan *p,const struct fat32_ops *ops,void *ctx);
#endif
