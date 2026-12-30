#ifndef NINJA_BROWSER_H
#define NINJA_BROWSER_H
#include <stddef.h>
#include <stdint.h>
#define BROWSER_URL_MAX 512u
#define BROWSER_TEXT_MAX 8192u
enum browser_url_status { BROWSER_URL_BAD, BROWSER_URL_HTTP, BROWSER_URL_HTTPS };
enum browser_media { BROWSER_MEDIA_UNSUPPORTED, BROWSER_MEDIA_TEXT, BROWSER_MEDIA_HTML };
enum browser_state { BROWSER_HOME, BROWSER_LOADING, BROWSER_READY, BROWSER_INVALID,
    BROWSER_TLS_REQUIRED, BROWSER_OFFLINE, BROWSER_FAILED, BROWSER_UNSUPPORTED, BROWSER_STOPPED };
struct browser_target {char host[254],path[BROWSER_URL_MAX+1];};
struct browser_page {char text[BROWSER_TEXT_MAX+1];unsigned length,truncated;};
struct browser {
    char url[BROWSER_URL_MAX+1];
    unsigned url_len,scroll,secure;
    enum browser_state state;
    struct browser_page page;
};
enum browser_url_status browser_url_parse(const char *,struct browser_target *);
/* Inert ASCII text extraction, never evaluates markup or loads resources.
 * Input size limited to existing HTTP RAM transport (16KiB). */
enum browser_media browser_content_type(const uint8_t *,size_t);
int browser_extract(enum browser_media,const uint8_t *,size_t,struct browser_page *);
/* Layout iterator: returns offset after one wrapped row, always advances. */
unsigned browser_row(const struct browser_page *,unsigned,unsigned,char *,unsigned);
#endif
