/*
 * certs.h — the machine's certificates, for the Wi-Fi service, which signs
 * in with them, and certutil, which changes them
 *
 * The trusted roots are the built-in ones (System32\ca-bundle.der, from
 * Mozilla's CA list) and those an administrator added, which are where
 * Windows keeps the machine's: HKLM\SOFTWARE\Microsoft\SystemCertificates\
 * ROOT\Certificates\<SHA-1 thumbprint>, value Blob in Windows' serialized
 * form.  The personal store ("My") is beside it, under MY, with the rest
 * of each certificate's chain; its private keys are files only
 * administrators and the system may open (System32\config\Keys).
 */
#pragma once

#include "os.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"

/* Before anything else: Mbed TLS (false if it cannot start) */
bool CertInit(void);
/* Mbed TLS's random number function: the kernel's pool */
int  CertRandom(void *ctx, unsigned char *out, size_t n);
/* An X.500 name's common name, as printable ASCII */
void CertCn(const mbedtls_x509_name *n, char *buf, int cap);
/* DER certificates back to back, onto @out: false if there are none */
bool CertParse(mbedtls_x509_crt *out, const void *der, size_t len);
/* A certificate's name: its CN, else its organization or unit */
void CertName(const mbedtls_x509_crt *c, char *buf, int cap);

/* The trusted roots into @out (initialized here), the built-in ones first:
 * *@builtin of them.  How many in all */
int  CertRoots(mbedtls_x509_crt *out, int *builtin);
/* Trust the CA certificates in a PEM or DER file: how many were added, or 0
 * with @err set */
int  CertAddRoots(const void *data, size_t len, char *err, int cap);
/* Stop trusting the added roots called @id (or with that SHA-1 thumbprint):
 * how many, the last one's name in @name; or 0 with @err set */
int  CertDeleteRoots(const char *id, char *name, int name_cap, char *err, int cap);

typedef struct {
    char               thumb[41];       /* the SHA-1 thumbprint, in hex */
    char               name[64], issuer[64];
    unsigned long long added;           /* when: a FILETIME */
} Personal;
#define PERSONAL_MAX 32
/* The personal store, in the order they were added */
int  CertPersonal(Personal out[PERSONAL_MAX]);
/* The one to sign in with as @user (its name, or the name without a
 * "DOMAIN\" or "@realm"), the newest for ""; -1 if none */
int  CertPersonalFor(const Personal *list, int n, const char *user);
/* One's chain, itself first, and its private key (both initialized here;
 * the caller frees them): false unless the caller may read the key */
bool CertPersonalLoad(const Personal *p, mbedtls_x509_crt *chain, mbedtls_pk_context *key);
/* Keep a certificate with its key: false with @err set */
bool CertPersonalAdd(mbedtls_x509_crt *chain, mbedtls_pk_context *key, char *err, int cap);
/* A PKCS #12 file's (pfx.h): 1 with its @name, or 0 with @err set */
int  CertImportPfx(const void *data, size_t len, const char *password, char *name, int name_cap, char *err, int cap);
int  CertDeletePersonal(const char *id, char *name, int name_cap, char *err, int cap);
