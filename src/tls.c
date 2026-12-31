/* Secure connections through AmiSSL. See tls.h. */

#include <stdio.h>
#include <string.h>

#include "tls.h"

#ifdef NO_AMISSL

int tls_available(char *err, int errlen)
{
    snprintf(err, (size_t)errlen, "This copy of Walkabout was built without AmiSSL, so it can't open "
             "secure (https://) pages. A secure proxy (Options > Network Preferences) can fetch them.");
    return 0;
}

Tls *tls_start(long sock, const char *host, char *err, int errlen)
{
    (void)sock;
    (void)host;
    tls_available(err, errlen);
    return NULL;
}

long tls_send(Tls *t, const char *buf, long len) { (void)t; (void)buf; (void)len; return -1; }
long tls_recv(Tls *t, char *buf, long len) { (void)t; (void)buf; (void)len; return -1; }
void tls_end(Tls *t) { (void)t; }
const char *tls_cipher(Tls *t) { (void)t; return ""; }
void tls_cleanup(void) { }

#else

#include <errno.h>
#include <exec/types.h>
#include <proto/exec.h>

#include <libraries/amisslmaster.h>
#include <libraries/amissl.h>
#include <amissl/amissl.h>
#include <proto/amisslmaster.h>
#include <proto/amissl.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>

extern struct Library *SocketBase;          /* opened in main.c */

struct Library *AmiSSLMasterBase, *AmiSSLBase, *AmiSSLExtBase;

struct Tls {
    SSL *ssl;
    char cipher[64];
};

static SSL_CTX *ctx;
static int tried;                           /* opening failed once: don't retry */
static char why[200];

int tls_available(char *err, int errlen)
{
    if (ctx)
        return 1;
    if (tried) {
        snprintf(err, (size_t)errlen, "%s", why);
        return 0;
    }
    tried = 1;
    if (!SocketBase) {
        snprintf(why, sizeof(why), "Secure pages need a TCP/IP stack.");
    } else if (!(AmiSSLMasterBase = OpenLibrary((CONST_STRPTR)"amisslmaster.library", AMISSLMASTER_MIN_VERSION))) {
        snprintf(why, sizeof(why), "Secure (https://) pages need AmiSSL 5 or later, which isn't installed. "
                 "It is free on Aminet (search for AmiSSL). Until then, a secure proxy "
                 "(Options > Network Preferences) can fetch them.");
    } else if (OpenAmiSSLTags(AMISSL_CURRENT_VERSION,
                              AmiSSL_UsesOpenSSLStructs, FALSE,
                              AmiSSL_GetAmiSSLBase, (ULONG)&AmiSSLBase,
                              AmiSSL_GetAmiSSLExtBase, (ULONG)&AmiSSLExtBase,
                              AmiSSL_SocketBase, (ULONG)SocketBase,
                              AmiSSL_ErrNoPtr, (ULONG)&errno,
                              TAG_DONE) != 0) {
        snprintf(why, sizeof(why), "AmiSSL is installed but too old for Walkabout: secure pages need "
                 "AmiSSL 6 or later (free on Aminet).");
        AmiSSLBase = AmiSSLExtBase = NULL;
    } else {
        OPENSSL_init_ssl(OPENSSL_INIT_SSL_DEFAULT, NULL);
        if ((ctx = SSL_CTX_new(TLS_client_method())) != NULL) {
            SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
            SSL_CTX_set_default_verify_paths(ctx);       /* AmiSSL:Certs */
            SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
            return 1;
        }
        snprintf(why, sizeof(why), "AmiSSL couldn't be set up (out of memory?).");
    }
    tls_cleanup();
    tried = 1;
    snprintf(err, (size_t)errlen, "%s", why);
    return 0;
}

static int is_ip(const char *host)
{
    const char *p;
    for (p = host; *p; p++)
        if (!((*p >= '0' && *p <= '9') || *p == '.' || *p == ':'))
            return 0;
    return 1;
}

/* A certificate problem in words. */
static void cert_problem(long v, const char *host, char *err, int errlen)
{
    const char *what;
    switch (v) {
    case X509_V_ERR_CERT_HAS_EXPIRED:
        what = "its security certificate has expired";
        break;
    case X509_V_ERR_CERT_NOT_YET_VALID:
        what = "its security certificate isn't valid yet (is the Amiga's clock right?)";
        break;
    case X509_V_ERR_HOSTNAME_MISMATCH:
        what = "its security certificate is for a different site";
        break;
    case X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT:
    case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:
        what = "its security certificate is self-signed, so nobody vouches for it";
        break;
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY:
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT:
        what = "its security certificate comes from an authority AmiSSL doesn't know";
        break;
    default:
        what = X509_verify_cert_error_string(v);
        break;
    }
    snprintf(err, (size_t)errlen, "Walkabout didn't open %s, because %s. The connection might not be private.",
             host, what);
}

Tls *tls_start(long sock, const char *host, char *err, int errlen)
{
    Tls *t;
    long v;
    int rc;

    if (!tls_available(err, errlen))
        return NULL;
    if (!(t = AllocVec(sizeof(*t), MEMF_CLEAR))) {
        snprintf(err, (size_t)errlen, "Out of memory.");
        return NULL;
    }
    if (!(t->ssl = SSL_new(ctx))) {
        FreeVec(t);
        snprintf(err, (size_t)errlen, "Out of memory.");
        return NULL;
    }
    SSL_set_fd(t->ssl, (int)sock);
    if (is_ip(host)) {
        X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(t->ssl), host);
    } else {
        SSL_set_tlsext_host_name(t->ssl, host);            /* which site, for shared servers */
        X509_VERIFY_PARAM_set1_host(SSL_get0_param(t->ssl), host, 0);
    }
    ERR_clear_error();
    rc = SSL_connect(t->ssl);
    if (rc != 1) {
        v = SSL_get_verify_result(t->ssl);
        if (v != X509_V_OK) {
            cert_problem(v, host, err, errlen);
        } else {
            unsigned long e = ERR_get_error();
            char detail[120];
            detail[0] = '\0';
            if (e)
                ERR_error_string_n(e, detail, sizeof(detail));
            snprintf(err, (size_t)errlen, "The secure connection to %s couldn't be set up%s%s.", host,
                     detail[0] ? ": " : "", detail);
        }
        SSL_free(t->ssl);
        FreeVec(t);
        return NULL;
    }
    {
        const SSL_CIPHER *c = SSL_get_current_cipher(t->ssl);
        snprintf(t->cipher, sizeof(t->cipher), "%s, %s", SSL_get_version(t->ssl),
                 c ? SSL_CIPHER_get_encryption((SSL_CIPHER *)c) : "?");
    }
    return t;
}

long tls_send(Tls *t, const char *buf, long len)
{
    int n = SSL_write(t->ssl, buf, (int)len);
    return n > 0 ? n : -1;
}

long tls_recv(Tls *t, char *buf, long len)
{
    int n = SSL_read(t->ssl, buf, (int)len);
    if (n > 0)
        return n;
    switch (SSL_get_error(t->ssl, n)) {
    case SSL_ERROR_ZERO_RETURN:
        return 0;                               /* closed properly */
    case SSL_ERROR_SYSCALL:
        /* many servers just close: fine once something has arrived */
        return ERR_peek_error() == 0 ? 0 : -1;
    default:
        return -1;
    }
}

void tls_end(Tls *t)
{
    if (!t)
        return;
    SSL_shutdown(t->ssl);
    SSL_free(t->ssl);
    FreeVec(t);
}

const char *tls_cipher(Tls *t)
{
    return t ? t->cipher : "";
}

void tls_cleanup(void)
{
    if (ctx) {
        SSL_CTX_free(ctx);
        ctx = NULL;
    }
    if (AmiSSLBase) {
        CloseAmiSSL();
        AmiSSLBase = AmiSSLExtBase = NULL;
    }
    if (AmiSSLMasterBase) {
        CloseLibrary(AmiSSLMasterBase);
        AmiSSLMasterBase = NULL;
    }
}

#endif
