#ifndef NINJA_SDK_STDIO_H
#define NINJA_SDK_STDIO_H
#include <stddef.h>
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
typedef struct ninja_stdio_file FILE;
#ifdef __cplusplus
extern "C" {
#endif
FILE *fopen(const char *,const char *);
int fclose(FILE *);
size_t fread(void *,size_t,size_t,FILE *);
size_t fwrite(const void *,size_t,size_t,FILE *);
int fflush(FILE *);
int fseek(FILE *,long,int);
long ftell(FILE *);
int feof(FILE *);
int ferror(FILE *);
void clearerr(FILE *);
int fgetc(FILE *);
int fputc(int,FILE *);
int remove(const char *);
#ifdef __cplusplus
}
#endif
#endif
