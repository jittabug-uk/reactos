/* Host-only real TLS provider and isolated peer. Never included in kernel. */
#include "https.h"
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
static const char reply[]="HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\nNINJA";
static const time_t trusted_time=1700000000;
struct tls_fixture {
    SSL_CTX *client_ctx,*server_ctx;
    SSL *client,*server;
    struct https_io wire;
    BIO_METHOD *method;
    unsigned sent,received,steps,begin,end,verified,request_len,response_sent;
    unsigned raw_eof,truncate,silent,bad_http;
    char request[1024];
};
static int wire_send(void *ctx,const uint8_t *p,size_t n){
    struct tls_fixture *f=ctx;
    if(++f->steps%5==0)return HTTPS_IO_WAIT;
    if(n>97)n=97;
    /* The protected wire must never contain plaintext HTTP request. */
    for(size_t i=0;i+4<=n;i++)assert(memcmp(p+i,"GET ",4));
    int w=BIO_write(SSL_get_rbio(f->server),p,(int)n);
    if(w>0)f->sent+=(unsigned)w;
    return w>0?w:HTTPS_IO_ERROR;
}
static int wire_recv(void *ctx,uint8_t *p,size_t n){
    struct tls_fixture *f=ctx;
    if(n>113)n=113;
    int r=BIO_read(SSL_get_wbio(f->server),p,(int)n);
    if(r>0){f->received+=(unsigned)r;return r;}
    return f->raw_eof?0:HTTPS_IO_WAIT;
}
static int bio_create(BIO *b){BIO_set_init(b,1);return 1;}
static int bio_destroy(BIO *b){(void)b;return 1;}
static long bio_ctrl(BIO *b,int cmd,long n,void *p){
    (void)b;(void)n;(void)p;return cmd==BIO_CTRL_FLUSH?1:0;
}
static int bio_write(BIO *b,const char *p,int n){
    struct https_io *io=BIO_get_data(b);BIO_clear_retry_flags(b);
    int r=io->send(io->context,(const uint8_t *)p,(size_t)n);
    if(r==HTTPS_IO_WAIT){BIO_set_retry_write(b);return -1;}return r;
}
static int bio_read(BIO *b,char *p,int n){
    struct https_io *io=BIO_get_data(b);BIO_clear_retry_flags(b);
    int r=io->recv(io->context,(uint8_t *)p,(size_t)n);
    if(r==HTTPS_IO_WAIT){BIO_set_retry_read(b);return -1;}return r;
}
static int begin(void *ctx,const char *host,const struct https_io *io){
    struct tls_fixture *f=ctx;f->begin++;f->wire=*io;
    f->client=SSL_new(f->client_ctx);if(!f->client)return 0;
    if(!SSL_set_tlsext_host_name(f->client,host)||!SSL_set1_host(f->client,host))return 0;
    SSL_set_hostflags(f->client,X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
    BIO *b=BIO_new(f->method);if(!b)return 0;
    BIO_set_data(b,&f->wire);SSL_set_bio(f->client,b,b);SSL_set_connect_state(f->client);
    return 1;
}
static int wait_result(SSL *ssl,int r){
    int e=SSL_get_error(ssl,r);
    return e==SSL_ERROR_WANT_READ||e==SSL_ERROR_WANT_WRITE;
}
static int handshake(void *ctx){
    struct tls_fixture *f=ctx;ERR_clear_error();
    int r=SSL_do_handshake(f->client);
    return r==1?1:wait_result(f->client,r)?0:-1;
}
static int verified(void *ctx){
    struct tls_fixture *f=ctx;
    if(!SSL_is_init_finished(f->client)||SSL_get_verify_result(f->client)!=X509_V_OK||
       !SSL_get0_peer_certificate(f->client)||!SSL_get0_peername(f->client)||
       SSL_version(f->client)<TLS1_2_VERSION)return 0;
    f->verified=1;return 1;
}
static int write_tls(void *ctx,const uint8_t *p,size_t n){
    struct tls_fixture *f=ctx;assert(f->verified);
    ERR_clear_error();int r=SSL_write(f->client,p,(int)n);
    return r>0?r:wait_result(f->client,r)?HTTPS_IO_WAIT:HTTPS_IO_ERROR;
}
static int read_tls(void *ctx,uint8_t *p,size_t n){
    struct tls_fixture *f=ctx;assert(f->verified);
    ERR_clear_error();int r=SSL_read(f->client,p,(int)n);
    if(r>0)return r;
    int e=SSL_get_error(f->client,r);
    if(e==SSL_ERROR_ZERO_RETURN)return 0;
    return e==SSL_ERROR_WANT_READ||e==SSL_ERROR_WANT_WRITE?HTTPS_IO_WAIT:HTTPS_IO_ERROR;
}
static void end(void *ctx){struct tls_fixture *f=ctx;SSL_free(f->client);f->client=NULL;f->end++;}
static void ext(X509 *x,X509 *issuer,int nid,const char *value){
    X509V3_CTX ctx;X509V3_set_ctx(&ctx,issuer,x,NULL,NULL,0);
    X509_EXTENSION *e=X509V3_EXT_conf_nid(NULL,&ctx,nid,value);assert(e&&X509_add_ext(x,e,-1));X509_EXTENSION_free(e);
}
static X509 *cert(EVP_PKEY *key,X509 *issuer,EVP_PKEY *signer,int ca,int expired){
    X509 *x=X509_new();assert(x&&X509_set_version(x,2));
    assert(ASN1_INTEGER_set(X509_get_serialNumber(x),ca?1:2));
    assert(ASN1_TIME_set(X509_getm_notBefore(x),trusted_time-86400));
    assert(ASN1_TIME_set(X509_getm_notAfter(x),trusted_time+(expired?-1:86400)));
    assert(X509_set_pubkey(x,key));
    X509_NAME *name=X509_get_subject_name(x);assert(X509_NAME_add_entry_by_txt(name,"CN",MBSTRING_ASC,
        (const unsigned char *)(ca?"Ninja fixture root":"ninja.test"),-1,-1,0));
    assert(X509_set_issuer_name(x,issuer?X509_get_subject_name(issuer):name));
    ext(x,issuer?issuer:x,NID_basic_constraints,ca?"critical,CA:TRUE":"critical,CA:FALSE");
    ext(x,issuer?issuer:x,NID_key_usage,ca?"critical,keyCertSign,cRLSign":"critical,digitalSignature");
    if(!ca){ext(x,issuer,NID_ext_key_usage,"serverAuth");ext(x,issuer,NID_subject_alt_name,"DNS:ninja.test");}
    assert(X509_sign(x,signer,EVP_sha256())>0);return x;
}
static void server_step(struct tls_fixture *f){
    if(f->silent)return;
    ERR_clear_error();
    if(!SSL_is_init_finished(f->server)){
        int r=SSL_do_handshake(f->server);if(r!=1)return;
    }
    if(!f->response_sent){
        size_t cap=sizeof(f->request)-1-f->request_len;
        if(!cap)return;
        ERR_clear_error();int n=SSL_read(f->server,f->request+f->request_len,(int)cap);
        if(n<=0)return;
        f->request_len+=(unsigned)n;f->request[f->request_len]=0;
        if(!strstr(f->request,"\r\n\r\n"))return;
        const char *r=f->bad_http?"HTTP/1.0 200 OK\r\nContent-Length: 9\r\n\r\nNINJA":reply;
        assert(SSL_write(f->server,r,(int)strlen(r))==(int)strlen(r));f->response_sent=1;
    }
    if(f->truncate){f->raw_eof=1;return;}
    if(!(SSL_get_shutdown(f->server)&SSL_SENT_SHUTDOWN))(void)SSL_shutdown(f->server);
}
static void run(int version,unsigned fault){
    /* Faults: wrong host, untrusted root, expired cert, unclean EOF,
     * truncated HTTP, timeout, untrusted clock, explicit cancel. */
    struct tls_fixture f={0};f.truncate=fault==4;f.bad_http=fault==5;f.silent=fault==6;
    EVP_PKEY *root_key=EVP_PKEY_Q_keygen(NULL,NULL,"EC","prime256v1");
    EVP_PKEY *leaf_key=EVP_PKEY_Q_keygen(NULL,NULL,"EC","prime256v1");assert(root_key&&leaf_key);
    X509 *root=cert(root_key,NULL,root_key,1,0),*leaf=cert(leaf_key,root,root_key,0,fault==3);
    f.client_ctx=SSL_CTX_new(TLS_client_method());f.server_ctx=SSL_CTX_new(TLS_server_method());assert(f.client_ctx&&f.server_ctx);
    assert(SSL_CTX_set_min_proto_version(f.client_ctx,TLS1_2_VERSION));
    assert(SSL_CTX_set_min_proto_version(f.server_ctx,version)&&SSL_CTX_set_max_proto_version(f.server_ctx,version));
    SSL_CTX_set_verify(f.client_ctx,SSL_VERIFY_PEER,NULL);
    X509_VERIFY_PARAM_set_time(SSL_CTX_get0_param(f.client_ctx),trusted_time+(fault==7?172800:0));
    if(fault!=2)assert(X509_STORE_add_cert(SSL_CTX_get_cert_store(f.client_ctx),root));
    assert(SSL_CTX_use_certificate(f.server_ctx,leaf)&&SSL_CTX_use_PrivateKey(f.server_ctx,leaf_key));
    f.server=SSL_new(f.server_ctx);assert(f.server);
    BIO *rb=BIO_new(BIO_s_mem()),*wb=BIO_new(BIO_s_mem());assert(rb&&wb);
    BIO_set_mem_eof_return(rb,-1);BIO_set_mem_eof_return(wb,-1);SSL_set_bio(f.server,rb,wb);SSL_set_accept_state(f.server);
    f.method=BIO_meth_new(BIO_TYPE_SOURCE_SINK,"fixture-wire");assert(f.method&&BIO_meth_set_create(f.method,bio_create)&&
        BIO_meth_set_destroy(f.method,bio_destroy)&&BIO_meth_set_ctrl(f.method,bio_ctrl)&&
        BIO_meth_set_read(f.method,bio_read)&&BIO_meth_set_write(f.method,bio_write));
    const struct https_io io={&f,wire_send,wire_recv};
    const struct https_provider p={&f,begin,handshake,verified,write_tls,read_tls,end};
    struct https_session s={0};uint32_t now=UINT32_MAX-200;
    assert(https_start(&s,&p,&io,fault==1?"wrong.test":"ninja.test","/CaseSensitive",now,12000));
    for(unsigned i=0;i<2000&&s.begun;i++){
        now+=10;server_step(&f);https_poll(&s,now);
        if(fault==8&&i==5)https_cancel(&s);
    }
    assert(f.begin==1&&f.end==1&&!s.begun);
    if(!fault){
        assert(s.phase==HTTPS_DONE&&s.body_len==5&&!memcmp(s.response+s.body_offset,"NINJA",5));
        assert(f.verified&&f.sent&&f.received&&strstr(f.request,"GET /CaseSensitive HTTP/1.0\r\nHost: ninja.test\r\n"));
    }else{
        assert(s.phase==HTTPS_FAILED&&!s.used&&!s.body_len);
        if(fault<=3||fault==6||fault==7||fault==8)assert(!f.request_len);
        for(unsigned i=0;i<sizeof(s.response);i++)assert(!s.response[i]);
    }
    SSL_free(f.server);SSL_CTX_free(f.server_ctx);SSL_CTX_free(f.client_ctx);BIO_meth_free(f.method);
    X509_free(root);X509_free(leaf);EVP_PKEY_free(root_key);EVP_PKEY_free(leaf_key);
}
void https_tests(void){
    assert(https_target_valid("example.com","/a?b=c"));
    assert(!https_target_valid("127.0.0.1","/")&&!https_target_valid("bad..host","/")&&
           !https_target_valid("-bad.test","/")&&!https_target_valid("a.test","/x\r\n"));
    for(unsigned f=0;f<=8;f++)run(TLS1_2_VERSION,f);
    run(TLS1_3_VERSION,0);run(TLS1_3_VERSION,4);
    puts("PASS: genuine host TLS 1.2/1.3 HTTPS, chain/hostname/time enforcement, encrypted wire, close_notify, truncation, timeout and cancel");
}
