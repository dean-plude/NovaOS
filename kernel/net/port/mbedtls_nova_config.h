/*
 * mbedtls_nova_config.h — what the kernel builds of Mbed TLS 3.6.7
 * (third_party/mbedtls; include/mbedtls/mbedtls_config.h there says what
 * each option is)
 *
 * Hashes; AES's key wrap and CMAC (Wi-Fi's key handshake, nt/wpa.c); RSA
 * and ECDSA signatures checked and X.509 read (driver signatures, nt/ci.c,
 * and drivers' CNG, nt/cng.c).  No TLS, key exchange or random
 * numbers: those are programs' (userland/netsurf/mbedtls_user_config.h).  No files
 * or clock, and no SSE or AES-NI code: the kernel runs with SSE disabled.
 */
#pragma once

/* The system: the kernel's heap (ke/mbedtls_platform.c) */
#define MBEDTLS_HAVE_ASM
#define MBEDTLS_NO_UDBL_DIVISION                    /* (no compiler runtime) */
#define MBEDTLS_PLATFORM_C
#define MBEDTLS_PLATFORM_MEMORY
#define MBEDTLS_PLATFORM_NO_STD_FUNCTIONS
#define MBEDTLS_PLATFORM_CALLOC_MACRO   nova_calloc
#define MBEDTLS_PLATFORM_FREE_MACRO     nova_free
#define MBEDTLS_PLATFORM_SNPRINTF_MACRO ksnprintf   /* (only names printed as text use it, which the kernel does not) */
#define MBEDTLS_ERROR_STRERROR_DUMMY
#define MBEDTLS_X509_REMOVE_INFO

/* Hashes */
#define MBEDTLS_MD_C
#define MBEDTLS_MD5_C                               /* (Microsoft's root of 1997) */
#define MBEDTLS_SHA1_C
#define MBEDTLS_SHA224_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_SHA384_C
#define MBEDTLS_SHA512_C
#define MBEDTLS_SHA3_C
#define MBEDTLS_PKCS5_C                             /* PBKDF2 */

/* AES */
#define MBEDTLS_AES_C
#define MBEDTLS_CIPHER_C
#define MBEDTLS_CMAC_C
#define MBEDTLS_NIST_KW_C

/* Signatures */
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_RSA_C
#define MBEDTLS_PKCS1_V15
#define MBEDTLS_PKCS1_V21
#define MBEDTLS_ECP_C
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_DP_SECP384R1_ENABLED
#define MBEDTLS_ECP_DP_SECP521R1_ENABLED
#define MBEDTLS_ECP_NIST_OPTIM
#define MBEDTLS_ECDSA_C

/* Certificates */
#define MBEDTLS_ASN1_PARSE_C
#define MBEDTLS_ASN1_WRITE_C
#define MBEDTLS_OID_C
#define MBEDTLS_PK_C
#define MBEDTLS_PK_PARSE_C
#define MBEDTLS_PK_PARSE_EC_EXTENDED
#define MBEDTLS_PK_PARSE_EC_COMPRESSED
#define MBEDTLS_X509_USE_C
#define MBEDTLS_X509_CRT_PARSE_C
#define MBEDTLS_X509_RSASSA_PSS_SUPPORT

#include <stddef.h>
void *nova_calloc(size_t n, size_t size);
void  nova_free(void *p);
int   ksnprintf(char *buf, size_t n, const char *fmt, ...);
