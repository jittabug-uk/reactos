#ifndef NINJA_SDK_STDIO_H
#define NINJA_SDK_STDIO_H
/* Bootstrap C declarations used by libc++ char_traits. Stream I/O is not
 * implemented yet. remove explicitly refuses the unsupported operation. */
#define EOF (-1)
#ifdef __cplusplus
extern "C" {
#endif
int remove(const char *path);
#ifdef __cplusplus
}
#endif
#endif
