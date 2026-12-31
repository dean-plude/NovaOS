/*
 * tls.c — the TLS session of an 802.1X sign-in (tls.h)
 */
#include "tls.h"
#include "certs.h"
#include "mbedtls/ssl.h"
#include "mbedtls/error.h"

#define EAP_TLS_BUF 32768

struct TlsEap {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config  conf;
    UINT8  *in, *out;           /* ciphertext from the server not yet read; to it not yet taken */
    UINT32  in_len, in_off, out_len;
    UINT32  verify;             /* mbedtls_ssl_get_verify_result after a failed handshake */
};

static mbedtls_x509_crt   *g_roots, *g_chain;
static mbedtls_pk_context *g_key;

void TlsUse(mbedtls_x509_crt *roots, mbedtls_x509_crt *chain, mbedtls_pk_context *key)
{
    g_roots = roots;
    g_chain = chain;
    g_key = key;
}

static int eap_send(void *ctx, const unsigned char *buf, size_t len)
{
    TlsEap *e = ctx;
    if (len > EAP_TLS_BUF - e->out_len) len = EAP_TLS_BUF - e->out_len;
    if (!len) return MBEDTLS_ERR_SSL_WANT_WRITE;
    memcpy(e->out + e->out_len, buf, len);
    e->out_len += (UINT32)len;
    return (int)len;
}

static int eap_recv(void *ctx, unsigned char *buf, size_t len)
{
    TlsEap *e = ctx;
    UINT32 left = e->in_len - e->in_off;
    if (!left) return MBEDTLS_ERR_SSL_WANT_READ;
    if (len > left) len = left;
    memcpy(buf, e->in + e->in_off, len);
    e->in_off += (UINT32)len;
    if (e->in_off == e->in_len) e->in_off = e->in_len = 0;
    return (int)len;
}

/* PEAP's and EAP-TLS's TLS: 1.2 (RFC 9427's TLS 1.3 for EAP is not what
 * Windows sends by default), the server's certificate checked against the
 * trusted roots; no session tickets */
static bool conf_setup(mbedtls_ssl_config *c, bool own_cert)
{
    if (!g_roots || mbedtls_ssl_config_defaults(c, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT))
        return false;
    mbedtls_ssl_conf_authmode(c, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(c, g_roots, NULL);
    mbedtls_ssl_conf_rng(c, CertRandom, NULL);
    mbedtls_ssl_conf_min_tls_version(c, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(c, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_session_tickets(c, MBEDTLS_SSL_SESSION_TICKETS_DISABLED);
    /* EAP-TLS: the client certificate (and the rest of its chain) with its key, when the server asks */
    return !own_cert || (g_chain && g_key && !mbedtls_ssl_conf_own_cert(c, g_chain, g_key));
}

TlsEap *TlsEapNew(int cert)
{
    TlsEap *e = calloc(1, sizeof(*e));
    if (!e) return NULL;
    e->in = calloc(1, EAP_TLS_BUF);
    e->out = calloc(1, EAP_TLS_BUF);
    mbedtls_ssl_init(&e->ssl);
    mbedtls_ssl_config_init(&e->conf);
    if (!e->in || !e->out || !conf_setup(&e->conf, cert >= 0) || mbedtls_ssl_setup(&e->ssl, &e->conf) ||
        mbedtls_ssl_set_hostname(&e->ssl, NULL)) {      /* (no host name: the server's is not a web address) */
        TlsEapFree(e);
        return NULL;
    }
    mbedtls_ssl_set_bio(&e->ssl, e, eap_send, eap_recv, NULL);
    return e;
}

void TlsEapInput(TlsEap *e, const void *data, UINT32 len)
{
    if (e->in_off) {
        memmove(e->in, e->in + e->in_off, e->in_len - e->in_off);
        e->in_len -= e->in_off;
        e->in_off = 0;
    }
    if (len > EAP_TLS_BUF - e->in_len) len = EAP_TLS_BUF - e->in_len;
    memcpy(e->in + e->in_len, data, len);
    e->in_len += len;
}

int TlsEapHandshake(TlsEap *e)
{
    int r = mbedtls_ssl_handshake(&e->ssl);
    if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) e->verify = mbedtls_ssl_get_verify_result(&e->ssl);
    if (!r) return 1;
    if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) return TLS_AGAIN;
    char why[96];
    Say("[TLS] EAP tunnel: handshake failed: %s", TlsEapErrorText(e, r, why, sizeof(why)));
    return r;
}

UINT32 TlsEapPending(TlsEap *e) { return e->out_len; }

UINT32 TlsEapOutput(TlsEap *e, UINT8 *out, UINT32 cap)
{
    UINT32 n = e->out_len < cap ? e->out_len : cap;
    memcpy(out, e->out, n);
    memmove(e->out, e->out + n, e->out_len - n);
    e->out_len -= n;
    return n;
}

int TlsEapWrite(TlsEap *e, const void *data, UINT32 len)
{
    int r = mbedtls_ssl_write(&e->ssl, data, len);
    return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ? TLS_AGAIN : r;
}

int TlsEapRead(TlsEap *e, void *buf, UINT32 cap)
{
    int r = mbedtls_ssl_read(&e->ssl, buf, cap);
    return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE ? TLS_AGAIN : r;
}

bool TlsEapUntrusted(TlsEap *e) { return e->verify != 0; }

const char *TlsEapErrorText(TlsEap *e, int err, char *buf, int cap)
{
    if (err == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED && (e->verify & MBEDTLS_X509_BADCERT_NOT_TRUSTED))
        return "Certificate is not trusted (unknown certificate authority)";
    if (err == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
        snprintf(buf, cap, "Certificate verification failed (flags 0x%x)", e->verify);
        return buf;
    }
    switch (err) {
    case MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE:
        return "Server refused the connection (TLS alert)";
    case MBEDTLS_ERR_SSL_BAD_PROTOCOL_VERSION:
        return "Server requires an unsupported TLS version";
    case MBEDTLS_ERR_SSL_HANDSHAKE_FAILURE:
        return "TLS handshake failed (no protocol or cipher in common)";
    case MBEDTLS_ERR_SSL_CONN_EOF:
        return "Connection closed during the TLS handshake";
    case MBEDTLS_ERR_SSL_ALLOC_FAILED:
        return "Out of memory";
    }
    char e2[80];
    mbedtls_strerror(err, e2, sizeof(e2));
    snprintf(buf, cap, "TLS error: %s", e2);
    return buf;
}

bool TlsEapExportKey(TlsEap *e, const char *label, UINT8 *out, UINT32 len)
{
    int r = mbedtls_ssl_export_keying_material(&e->ssl, out, len, label, strlen(label), NULL, 0, 0);
    return r == 0;
}

void TlsEapPeerName(TlsEap *e, char *buf, int cap)
{
    buf[0] = '\0';
    const mbedtls_x509_crt *c = mbedtls_ssl_get_peer_cert(&e->ssl);
    if (!c) return;
    CertCn(&c->subject, buf, cap);
}

void TlsEapFree(TlsEap *e)
{
    mbedtls_ssl_free(&e->ssl);
    mbedtls_ssl_config_free(&e->conf);
    if (e->in) memset(e->in, 0, EAP_TLS_BUF);
    if (e->out) memset(e->out, 0, EAP_TLS_BUF);
    free(e->in);
    free(e->out);
    free(e);
}
