/*
 * certs.c — the machine's certificates (certs.h)
 */
#include <windows.h>
#include <winternl.h>
#include <ctype.h>
#include "certs.h"
#include "pfx.h"
#include "tls_glue.h"
#include "mbedtls/error.h"
#include "mbedtls/oid.h"
#include "mbedtls/sha1.h"
#include "mbedtls/platform_util.h"

#define STORES     "SOFTWARE\\Microsoft\\SystemCertificates"
#define ROOTS_KEY  STORES "\\ROOT\\Certificates"
#define MY_KEY     STORES "\\MY\\Certificates"
#define KEYS       "C:\\Windows\\System32\\config\\Keys"
#define BUNDLE     "C:\\Windows\\System32\\ca-bundle.der"
#define PROP_DER   0x20u                /* CERT_CERT_PROP_ID */
#define BLOB_MAX_  65536u               /* one certificate's, or a chain's */

bool CertInit(void) { return !nova_tls_start(); }

bool CertParse(mbedtls_x509_crt *out, const void *der, size_t len) { return nova_tls_parse_roots(out, der, len) > 0; }

int CertRandom(void *ctx, unsigned char *out, size_t n)
{
    (void)ctx;
    RandomBytes(out, n);
    return 0;
}

void RandomBytes(UINT8 *out, size_t len)
{
    for (size_t n; len; out += n, len -= n) {
        n = len < 4096 ? len : 4096;
        if (!NT_SUCCESS(NtNovaGetRandom(out, (ULONG)n))) abort();
    }
}

/* -----------------------------------------------------------------------
 * Names and thumbprints
 * ----------------------------------------------------------------------- */
/* Copy an X.500 string value as printable ASCII (BMPString: low bytes) */
static void copy_str(const mbedtls_x509_buf *v, char *buf, int cap)
{
    int o = 0;
    size_t step = v->tag == MBEDTLS_ASN1_BMP_STRING ? 2 : 1;
    for (size_t i = step - 1; i < v->len && o < cap - 1; i += step) {
        UINT8 c = v->p[i];
        if (step == 2 && v->p[i - 1]) c = '?';
        buf[o++] = (c >= 0x20 && c < 0x7F) ? (char)c : (c >= 0x80 ? '?' : ' ');
    }
    buf[o] = '\0';
}

void CertCn(const mbedtls_x509_name *n, char *buf, int cap)
{
    buf[0] = '\0';
    for (; n; n = n->next)
        if (!MBEDTLS_OID_CMP(MBEDTLS_OID_AT_CN, &n->oid)) copy_str(&n->val, buf, cap);
}

void CertName(const mbedtls_x509_crt *c, char *buf, int cap)
{
    int best = 3;
    buf[0] = '\0';
    for (const mbedtls_x509_name *n = &c->subject; n; n = n->next) {
        int rank = !MBEDTLS_OID_CMP(MBEDTLS_OID_AT_CN, &n->oid) ? 0 :
                   !MBEDTLS_OID_CMP(MBEDTLS_OID_AT_ORGANIZATION, &n->oid) ? 1 :
                   !MBEDTLS_OID_CMP(MBEDTLS_OID_AT_ORG_UNIT, &n->oid) ? 2 : 3;
        if (rank < best) { copy_str(&n->val, buf, cap); best = rank; }
    }
}

static void thumb_of(const mbedtls_x509_crt *c, char out[41])
{
    UINT8 h[20];
    mbedtls_sha1(c->raw.p, c->raw.len, h);
    for (int i = 0; i < 20; i++) sprintf(out + 2 * i, "%02X", h[i]);
}

/* Does @id (a certificate's name, or its thumbprint, spaces and colons
 * allowed) name the certificate @name with @thumb? */
static bool is_it(const char *id, const char *name, const char *thumb)
{
    if (name[0] && !_stricmp(id, name)) return true;
    int n = 0;
    for (; *id; id++) {
        if (*id == ' ' || *id == ':') continue;
        if (n >= 40 || toupper((UINT8)*id) != thumb[n]) return false;
        n++;
    }
    return n == 40;
}

/* -----------------------------------------------------------------------
 * The registry
 * ----------------------------------------------------------------------- */
static bool put_key(const char *store, const char *thumb, HKEY *k)
{
    char path[sizeof(MY_KEY) + 64];
    snprintf(path, sizeof(path), "%s\\%s", store, thumb);
    return !RegCreateKeyExA(HKEY_LOCAL_MACHINE, path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, k, NULL);
}

static bool get_key(const char *store, const char *thumb, HKEY *k)
{
    char path[sizeof(MY_KEY) + 64];
    snprintf(path, sizeof(path), "%s\\%s", store, thumb);
    return !RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, k);
}

static bool delete_key(const char *store, const char *thumb)
{
    HKEY k;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, store, 0, KEY_ALL_ACCESS, &k)) return false;
    LSTATUS e = RegDeleteTreeA(k, thumb);
    RegCloseKey(k);
    return !e;
}

/* A value's bytes, for free(); NULL if there is none */
static BYTE *get_value(HKEY k, const char *name, DWORD *n)
{
    *n = BLOB_MAX_;
    BYTE *b = malloc(BLOB_MAX_);
    if (b && !RegQueryValueExA(k, name, NULL, NULL, b, n) && *n) return b;
    free(b);
    return NULL;
}

/* The certificate as Windows serializes one: its properties (id, 1, length,
 * data), of which the DER is one */
static bool put_cert(HKEY k, const mbedtls_x509_crt *c)
{
    DWORD head[3] = { PROP_DER, 1, (DWORD)c->raw.len };
    BYTE *b = malloc(sizeof(head) + c->raw.len);
    if (!b) return false;
    memcpy(b, head, sizeof(head));
    memcpy(b + sizeof(head), c->raw.p, c->raw.len);
    LSTATUS e = RegSetValueExA(k, "Blob", 0, REG_BINARY, b, (DWORD)(sizeof(head) + c->raw.len));
    free(b);
    return !e;
}

/* ... and back, onto @out */
static bool get_cert(HKEY k, mbedtls_x509_crt *out)
{
    DWORD n;
    BYTE *b = get_value(k, "Blob", &n);
    bool ok = false;
    for (DWORD p = 0; b && !ok && p + 12 <= n;) {
        DWORD head[3];
        memcpy(head, b + p, sizeof(head));
        if (head[2] > n - p - 12) break;
        if (head[0] == PROP_DER) ok = !mbedtls_x509_crt_parse_der(out, b + p + 12, head[2]);
        p += 12 + head[2];
    }
    free(b);
    return ok;
}

/* -----------------------------------------------------------------------
 * Trusted roots
 * ----------------------------------------------------------------------- */
static int added_roots(mbedtls_x509_crt *out)
{
    HKEY store;
    int n = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, ROOTS_KEY, 0, KEY_READ, &store)) return 0;
    char thumb[64];
    DWORD len;
    for (DWORD i = 0; len = sizeof(thumb), !RegEnumKeyExA(store, i, thumb, &len, NULL, NULL, NULL, NULL); i++) {
        HKEY k;
        if (RegOpenKeyExA(store, thumb, 0, KEY_READ, &k)) continue;
        n += get_cert(k, out);
        RegCloseKey(k);
    }
    RegCloseKey(store);
    return n;
}

int CertRoots(mbedtls_x509_crt *out, int *builtin)
{
    mbedtls_x509_crt_init(out);
    int n = nova_tls_load_roots(out, BUNDLE);
    if (builtin) *builtin = n;
    return n + added_roots(out);
}

static bool in_list(const mbedtls_x509_crt *list, const mbedtls_x509_crt *c)
{
    for (; list && list->raw.len; list = list->next)
        if (list->raw.len == c->raw.len && !memcmp(list->raw.p, c->raw.p, c->raw.len)) return true;
    return false;
}

int CertAddRoots(const void *data, size_t len, char *err, int cap)
{
    mbedtls_x509_crt have, in;
    int added = 0, dups = 0, not_ca = 0, denied = 0;
    snprintf(err, cap, "Out of memory");
    BYTE *copy = calloc(1, len + 1);                    /* (PEM: with its NUL counted) */
    if (!copy) return 0;
    memcpy(copy, data, len);
    mbedtls_x509_crt_init(&in);
    int r = mbedtls_x509_crt_parse(&in, copy, strstr((char *)copy, "-----BEGIN") ? len + 1 : len);
    free(copy);
    if (r < 0) {
        char e[64];
        mbedtls_strerror(r, e, sizeof(e));
        snprintf(err, cap, "Not a valid certificate (%s)", e);
        mbedtls_x509_crt_free(&in);
        return 0;
    }
    CertRoots(&have, NULL);
    for (mbedtls_x509_crt *c = &in; c && c->raw.len; c = c->next) {
        if (!mbedtls_x509_crt_get_ca_istrue(c)) { not_ca++; continue; }
        if (in_list(&have, c)) { dups++; continue; }
        char thumb[41];
        HKEY k;
        thumb_of(c, thumb);
        if (!put_key(ROOTS_KEY, thumb, &k)) { denied++; continue; }
        if (put_cert(k, c)) added++;
        else denied++;
        RegCloseKey(k);
    }
    mbedtls_x509_crt_free(&have);
    mbedtls_x509_crt_free(&in);
    snprintf(err, cap, "%s", denied ? "Access is denied." : dups ? "Certificate is already trusted" :
             not_ca ? "Not a CA certificate (basicConstraints CA:FALSE)" : "No certificates found");
    return added;
}

int CertDeleteRoots(const char *id, char *name, int name_cap, char *err, int cap)
{
    mbedtls_x509_crt roots;
    int builtin, i = 0, removed = 0, kept = 0, denied = 0;
    CertRoots(&roots, &builtin);
    for (mbedtls_x509_crt *c = &roots; c && c->raw.len; c = c->next, i++) {
        char thumb[41], n[72];
        thumb_of(c, thumb);
        CertName(c, n, sizeof(n));
        if (!is_it(id, n, thumb)) continue;
        if (i < builtin) kept++;
        else if (!delete_key(ROOTS_KEY, thumb)) denied++;
        else { removed++; snprintf(name, name_cap, "%s", n); }
    }
    mbedtls_x509_crt_free(&roots);
    snprintf(err, cap, "%s", denied ? "Access is denied." :
             kept ? "A built-in root (from the Mozilla CA list) cannot be removed" : "Cannot find object or property.");
    return removed;
}

/* -----------------------------------------------------------------------
 * The personal store
 * ----------------------------------------------------------------------- */
static void key_path(const char *thumb, char path[MAX_PATH]) { snprintf(path, MAX_PATH, KEYS "\\%s.key", thumb); }

int CertPersonal(Personal out[PERSONAL_MAX])
{
    HKEY store;
    int n = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, MY_KEY, 0, KEY_READ, &store)) return 0;
    char thumb[64];
    DWORD len;
    for (DWORD i = 0; n < PERSONAL_MAX && (len = sizeof(thumb), !RegEnumKeyExA(store, i, thumb, &len, NULL, NULL, NULL, NULL)); i++) {
        HKEY k;
        mbedtls_x509_crt c;
        if (len != 40 || RegOpenKeyExA(store, thumb, 0, KEY_READ, &k)) continue;
        mbedtls_x509_crt_init(&c);
        if (get_cert(k, &c)) {
            Personal p = { 0 };
            DWORD size = sizeof(p.added);
            strcpy(p.thumb, thumb);
            CertCn(&c.subject, p.name, sizeof(p.name));
            CertCn(&c.issuer, p.issuer, sizeof(p.issuer));
            RegQueryValueExA(k, "Added", NULL, NULL, (BYTE *)&p.added, &size);
            int at = n++;                               /* (oldest first) */
            for (; at && out[at - 1].added > p.added; at--) out[at] = out[at - 1];
            out[at] = p;
        }
        mbedtls_x509_crt_free(&c);
        RegCloseKey(k);
    }
    RegCloseKey(store);
    return n;
}

int CertPersonalFor(const Personal *list, int n, const char *user)
{
    if (!user[0]) return n - 1;
    const char *bare = strrchr(user, '\\');             /* "CORP\\alice", "alice@corp" */
    bare = bare ? bare + 1 : user;
    size_t bl = strcspn(bare, "@");
    for (int i = n - 1; i >= 0; i--)
        if (!_stricmp(list[i].name, user) || (strlen(list[i].name) == bl && !_strnicmp(list[i].name, bare, bl))) return i;
    return -1;
}

bool CertPersonalLoad(const Personal *p, mbedtls_x509_crt *chain, mbedtls_pk_context *key)
{
    HKEY k;
    char path[MAX_PATH];
    bool ok = false;
    mbedtls_x509_crt_init(chain);
    mbedtls_pk_init(key);
    if (!get_key(MY_KEY, p->thumb, &k)) return false;
    if (get_cert(k, chain)) {
        DWORD n, got = 0;
        BYTE *rest = get_value(k, "Chain", &n), *der = malloc(BLOB_MAX_);
        if (rest) CertParse(chain, rest, n);
        free(rest);
        key_path(p->thumb, path);
        HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        ok = f != INVALID_HANDLE_VALUE && der && ReadFile(f, der, BLOB_MAX_, &got, NULL) &&
             !mbedtls_pk_parse_key(key, der, got, NULL, 0, CertRandom, NULL) &&
             !mbedtls_pk_check_pair(&chain->pk, key, CertRandom, NULL);
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (der) mbedtls_platform_zeroize(der, BLOB_MAX_);
        free(der);
    }
    RegCloseKey(k);
    if (!ok) {
        mbedtls_x509_crt_free(chain);
        mbedtls_pk_free(key);
    }
    return ok;
}

/* The private key's file, which only administrators and the system may open
 * (the folder it is in, System32\config, is theirs) */
static bool write_key(const char *thumb, mbedtls_pk_context *key)
{
    char path[MAX_PATH];
    DWORD put;
    BYTE *der = malloc(BLOB_MAX_);
    int n = der ? mbedtls_pk_write_key_der(key, der, BLOB_MAX_) : 0;     /* (at the end of the room it is given) */
    CreateDirectoryA(KEYS, NULL);
    key_path(thumb, path);
    HANDLE f = n > 0 ? CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL) : INVALID_HANDLE_VALUE;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, der + BLOB_MAX_ - n, (DWORD)n, &put, NULL) && put == (DWORD)n;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (der) mbedtls_platform_zeroize(der, BLOB_MAX_);
    free(der);
    return ok;
}

bool CertPersonalAdd(mbedtls_x509_crt *chain, mbedtls_pk_context *key, char *err, int cap)
{
    char thumb[41];
    HKEY k;
    thumb_of(chain, thumb);
    if (get_key(MY_KEY, thumb, &k)) {
        RegCloseKey(k);
        snprintf(err, cap, "The certificate is already in the personal store");
        return false;
    }
    snprintf(err, cap, "Access is denied.");
    if (!write_key(thumb, key) || !put_key(MY_KEY, thumb, &k)) return false;
    size_t rest = 0;
    for (const mbedtls_x509_crt *c = chain->next; c && c->raw.len; c = c->next) rest += c->raw.len;
    BYTE *b = malloc(rest + 1);
    size_t o = 0;
    for (const mbedtls_x509_crt *c = chain->next; b && c && c->raw.len; o += c->raw.len, c = c->next)
        memcpy(b + o, c->raw.p, c->raw.len);
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    bool ok = b && put_cert(k, chain) && (!rest || !RegSetValueExA(k, "Chain", 0, REG_BINARY, b, (DWORD)rest)) &&
              !RegSetValueExA(k, "Added", 0, REG_QWORD, (const BYTE *)&now, sizeof(now));
    free(b);
    RegCloseKey(k);
    return ok;
}

int CertImportPfx(const void *data, size_t len, const char *password, char *name, int name_cap, char *err, int cap)
{
    mbedtls_x509_crt chain;
    mbedtls_pk_context key;
    mbedtls_x509_crt_init(&chain);
    mbedtls_pk_init(&key);
    int r = PfxParse(data, len, password, &chain, &key, CertRandom, NULL);
    bool ok = r == PFX_OK && CertPersonalAdd(&chain, &key, err, cap);
    if (r != PFX_OK) snprintf(err, cap, "%s", PfxErrorText(r));
    if (ok) CertCn(&chain.subject, name, name_cap);
    mbedtls_x509_crt_free(&chain);
    mbedtls_pk_free(&key);
    return ok;
}

int CertDeletePersonal(const char *id, char *name, int name_cap, char *err, int cap)
{
    Personal *list = malloc(PERSONAL_MAX * sizeof(*list));
    int n = list ? CertPersonal(list) : 0, removed = 0, denied = 0;
    for (int i = 0; i < n; i++) {
        char path[MAX_PATH];
        if (!is_it(id, list[i].name, list[i].thumb)) continue;
        key_path(list[i].thumb, path);
        if (!delete_key(MY_KEY, list[i].thumb)) { denied++; continue; }
        DeleteFileA(path);
        removed++;
        snprintf(name, name_cap, "%s", list[i].name);
    }
    free(list);
    snprintf(err, cap, "%s", denied ? "Access is denied." : "Cannot find object or property.");
    return removed;
}
