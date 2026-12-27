#ifndef NINJA_NTFS_RECIPE_H
#define NINJA_NTFS_RECIPE_H
#include <stdint.h>
#include "fat32.h"
struct ntfs_recipe {
    const uint8_t *data;
    uint32_t size;
    uint32_t first,sectors,records;
};
int ntfs_recipe_validate(const uint8_t *data,uint32_t size,struct ntfs_recipe *out);
/* Geometry-specific prebuilt blank NTFS metadata, not a general NTFS formatter. */
int ntfs_recipe_apply(const struct ntfs_recipe *r,const struct fat32_ops *ops,void *ctx);
#endif
