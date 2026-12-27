#ifndef NINJA_INSTALL_H
#define NINJA_INSTALL_H
#include <stdint.h>
#include "fat32.h"
#define INSTALL_FIRST 2048u
#define INSTALL_COUNT 204800u
#define INSTALL_END (INSTALL_FIRST+INSTALL_COUNT)
struct boot_recipe {const uint8_t *data;uint32_t size,records;};
int install_layout_validate(const uint8_t mbr[512],uint64_t sectors);
int boot_recipe_validate(const uint8_t *data,uint32_t size,struct boot_recipe *out);
/* 1: written and verified, 0: rejected without writes, -1: incomplete. */
int boot_install_apply(const struct boot_recipe *recipe,const uint8_t old_mbr[512],
                       uint64_t sectors,const struct fat32_ops *ops,void *ctx);
#endif
