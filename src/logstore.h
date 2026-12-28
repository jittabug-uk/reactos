#ifndef NINJA_LOGSTORE_H
#define NINJA_LOGSTORE_H
#include <stdint.h>
#define LOG_FILE_BYTES 65536u
#define LOG_SLOT_SECTORS 64u
#define LOG_TEXT_MAX 16384u
/* Only the explicitly identified report file is accessible to these callbacks. */
struct log_ops {
    int (*read)(void *ctx,unsigned sector,unsigned count,uint8_t *data);
    int (*write)(void *ctx,unsigned sector,unsigned count,const uint8_t *data);
    int (*flush)(void *ctx);
};
struct log_info {
    uint64_t sequence;
    uint32_t length,dropped,checksum;
    unsigned slot;
};
/* Returns latest intact slot; empty seed has sequence zero. */
int logstore_read(const struct log_ops *ops,void *ctx,struct log_info *info,uint8_t text[LOG_TEXT_MAX]);
/* Invalidate alternate header, flush payload, then publish new header last.
 * The previously intact slot is never modified during this transaction. */
int logstore_save(const struct log_ops *ops,void *ctx,const uint8_t *text,unsigned length,uint32_t dropped,struct log_info *info);
/* Identical transaction protocol, distinct on-disk magic. */
int appstore_read(const struct log_ops *,void *,struct log_info *,uint8_t text[LOG_TEXT_MAX]);
int appstore_save(const struct log_ops *,void *,const uint8_t *,unsigned,struct log_info *);
#endif
