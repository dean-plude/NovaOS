/*
 * tls.h — the TLS session of an 802.1X sign-in: PEAP's tunnel, or
 * EAP-TLS's handshake (eap.c), on Mbed TLS (third_party/mbedtls)
 */
#pragma once

#include "os.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"

/* What the sessions made from now on trust, and the certificate they sign
 * in with (NULL: none): the caller's, kept until they are freed */
void TlsUse(mbedtls_x509_crt *roots, mbedtls_x509_crt *chain, mbedtls_pk_context *key);

#define TLS_AGAIN   0          /* would block: wait for more from the server */

/* EAP sessions: a TLS 1.2 client over memory, for PEAP's
 * tunnel.  The server's certificate must chain to a trusted
 * root; its name is not checked (it is no web address).  Ciphertext from
 * the server goes in with TlsEapInput, TlsEapHandshake/Read/Write run the
 * protocol, and what it has to send waits until TlsEapOutput takes it. */
typedef struct TlsEap TlsEap;
/* @cert: 0 to sign in with TlsUse's certificate when the server asks for
 * one (EAP-TLS), or -1 (PEAP) */
TlsEap     *TlsEapNew(int cert);             /* NULL without TLS or memory */
void        TlsEapInput(TlsEap *e, const void *data, UINT32 len);
int         TlsEapHandshake(TlsEap *e);      /* 1 = complete, TLS_AGAIN, or a negative error */
UINT32      TlsEapPending(TlsEap *e);        /* bytes waiting to go to the server */
UINT32      TlsEapOutput(TlsEap *e, UINT8 *out, UINT32 cap);
int         TlsEapWrite(TlsEap *e, const void *data, UINT32 len);
int         TlsEapRead(TlsEap *e, void *buf, UINT32 cap);
bool        TlsEapUntrusted(TlsEap *e);      /* the handshake failed on the server's certificate */
const char *TlsEapErrorText(TlsEap *e, int err, char *buf, int cap);
/* RFC 5705 keying material with @label and no context (PEAP's MSK: "client EAP encryption") */
bool        TlsEapExportKey(TlsEap *e, const char *label, UINT8 *out, UINT32 len);
void        TlsEapPeerName(TlsEap *e, char *buf, int cap);  /* the server certificate's CN */
void        TlsEapFree(TlsEap *e);
