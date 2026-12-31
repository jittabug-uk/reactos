#include "browser.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void urls(void){
    struct browser_target t;
    assert(browser_url_parse("http://EXAMPLE.com/Case?q=1",&t)==BROWSER_URL_HTTP);
    assert(!strcmp(t.host,"example.com")&&!strcmp(t.path,"/Case?q=1"));
    assert(browser_url_parse("http://192.168.0.1",&t)==BROWSER_URL_HTTP&&!strcmp(t.path,"/"));
    assert(browser_url_parse("http://example.com?a=%2F",&t)==BROWSER_URL_HTTP&&!strcmp(t.path,"/?a=%2F"));
    assert(browser_url_parse("HTTPS://EXAMPLE.com/Case",&t)==BROWSER_URL_HTTPS&&!strcmp(t.host,"example.com")&&!strcmp(t.path,"/Case"));
    assert(browser_url_parse("https://bad..host/",&t)==BROWSER_URL_BAD);
    const char *bad[]={"","example.com","file:///tmp/foo","javascript:alert(1)","http://","http://-a.com/",
        "http://a-.com","http://a..com","http://a.com.","http://a.com:8080","http://u:p@a.com",
        "http://a.com/a b","http://a.com/a\r\nHost:x","http://a.com/%xx","http://a.com/%2","http://a.com/#x",
        "http://a.com/\\","http://a.com/\""};
    for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++)assert(browser_url_parse(bad[i],&t)==BROWSER_URL_BAD);
    char large[514];memset(large,'a',513);large[513]=0;assert(browser_url_parse(large,&t)==BROWSER_URL_BAD);
}
static void navigation(void){
    char url[BROWSER_URL_MAX+1];
    assert(browser_address("Example.com/Case",url)&&!strcmp(url,"https://Example.com/Case"));
    assert(browser_address("http://192.168.0.1",url)&&!strcmp(url,"http://192.168.0.1"));
    assert(!browser_address("file:///tmp/a",url));
    assert(browser_address(url,url)&&!strcmp(url,"http://192.168.0.1"));
    #define REDIR(from,to) browser_redirect_url(from,(const uint8_t *)(to),sizeof(to)-1,url)
    assert(REDIR("http://example.com/a","https://example.com/Case")&&!strcmp(url,"https://example.com/Case"));
    assert(REDIR("https://Example.com/a","/Case?x=1")&&!strcmp(url,"https://example.com/Case?x=1"));
    assert(REDIR(url,"/Next")&&!strcmp(url,"https://example.com/Next"));
    assert(!REDIR("https://example.com/a","http://example.com/a"));
    assert(!REDIR("https://example.com/a","https://EXAMPLE.com/a"));
    assert(!REDIR("https://example.com/a","/a"));
    assert(!REDIR("http://example.com/a","//other.test/a"));
    assert(!REDIR("http://example.com/a","javascript:alert(1)"));
    assert(!REDIR("http://example.com/a","https://user@other.test/a"));
    assert(!REDIR("http://example.com/a","/bad\r\nHost:x"));
    assert(!REDIR("http://example.com/a","/a#frag"));
    #undef REDIR
}
#define TYPE(s) browser_content_type((const uint8_t *)(s),sizeof(s)-1)
static void media(void){
    assert(TYPE("HTTP/1.0 200 OK\r\nCONTENT-TYPE: Text/HTML; charset=utf-8\r\n\r\n")==BROWSER_MEDIA_HTML);
    assert(TYPE("HTTP/1.0 200 OK\r\nContent-Type: text/plain \r\n\r\n")==BROWSER_MEDIA_TEXT);
    assert(!TYPE("HTTP/1.0 200 OK\r\n\r\n"));
    assert(!TYPE("HTTP/1.0 200 OK\r\nContent-Type: image/png\r\n\r\n"));
    assert(!TYPE("HTTP/1.0 200 OK\r\nContent-Type: text/html\r\nContent-Type: text/plain\r\n\r\n"));
    assert(!TYPE("HTTP/1.0 200 OK\r\nContent-Type: text/html extra\r\n\r\n"));
}
static void render(void){
    struct browser_page p;
    static const uint8_t html[]="<!DOCTYPE html><html><head><title>hidden</title></head><body>"
        "<h1>Welcome &amp; hello</h1><!--comment--><p>Read &lt;text&gt;</p>"
        "<script>BAD <p>secret</p></script><style>hidden2</style>"
        "<a href=\"https://example.com/>\">Link text</a><img src='external'>"
        "<iframe>embedded</iframe><br>Done</body></html>";
    assert(browser_extract(BROWSER_MEDIA_HTML,html,sizeof(html)-1,&p));
    assert(!strcmp(p.text,"Welcome & hello\nRead <text>\nLink text\nDone"));
    assert(!strstr(p.text,"BAD")&&!strstr(p.text,"https")&&!strstr(p.text,"embedded"));
    const uint8_t plain[]="Hello\nthere\x01\xff";
    assert(browser_extract(BROWSER_MEDIA_TEXT,plain,sizeof(plain)-1,&p)&&!strcmp(p.text,"Hello\nthere??"));
    char row[10];unsigned at=browser_row(&p,0,4,row,sizeof(row));assert(at==4&&!strcmp(row,"Hell"));
    at=browser_row(&p,at,4,row,sizeof(row));assert(at==6&&!strcmp(row,"o"));
    assert(browser_row(&p,at,4,row,sizeof(row))==10&&!strcmp(row,"ther"));
    uint8_t big[16384];memset(big,'X',sizeof(big));
    assert(browser_extract(BROWSER_MEDIA_TEXT,big,sizeof(big),&p)&&p.truncated&&p.length==BROWSER_TEXT_MAX&&!p.text[p.length]);
    assert(!browser_extract(BROWSER_MEDIA_UNSUPPORTED,big,sizeof(big),&p));
    static const uint8_t malformed[]="<p>Safe</p><script>hidden until EOF";
    assert(browser_extract(BROWSER_MEDIA_HTML,malformed,sizeof(malformed)-1,&p)&&!strcmp(p.text,"Safe\n"));
    /* All prefixes of malformed/quoted markup remain bounded. */
    for(unsigned i=0;i<sizeof(html);i++)assert(browser_extract(BROWSER_MEDIA_HTML,html,i,&p)&&p.length<=BROWSER_TEXT_MAX);
}
int main(void){urls();navigation();media();render();puts("PASS: browser URL, HTTP content type, inert HTML extraction, malformed input, bounded text and scrolling");}
