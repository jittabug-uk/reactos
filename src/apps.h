#ifndef NINJA_APPS_H
#define NINJA_APPS_H
#include <stdint.h>
#define APP_LIMIT 4
#define APP_PACKAGE_MAX 512
#define APP_TITLE_MAX 24
#define APP_BODY_MAX 240
enum app_kind {APP_EMPTY,APP_CARD,APP_COUNTER};
struct ninja_app {enum app_kind kind;char title[APP_TITLE_MAX+1],body[APP_BODY_MAX+1];unsigned count;};
struct app_catalog {struct ninja_app entries[APP_LIMIT];};
/* Strict data-only package parsing. No executable code or disk writes. */
int app_install(struct app_catalog *,const uint8_t *,unsigned);
int app_install_demo(struct app_catalog *);
int app_remove(struct app_catalog *,unsigned);
int app_increment(struct app_catalog *,unsigned);
#define APP_CATALOG_MAX (8u+APP_LIMIT*(7u+APP_TITLE_MAX+APP_BODY_MAX))
unsigned app_catalog_encode(const struct app_catalog *,uint8_t out[APP_CATALOG_MAX]);
int app_catalog_decode(struct app_catalog *,const uint8_t *,unsigned);
#endif
