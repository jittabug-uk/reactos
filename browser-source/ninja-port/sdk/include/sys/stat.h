#ifndef NINJA_SDK_STAT_H
#define NINJA_SDK_STAT_H
#include <unistd.h>
/* Deliberately incomplete stat layout; no filesystem timestamps or mode
 * metadata are supplied by the native RAM backend yet. */
struct stat { off_t st_size; };
#ifdef __cplusplus
extern "C" {
#endif
int fstat(int,struct stat *);
#ifdef __cplusplus
}
#endif
#endif
