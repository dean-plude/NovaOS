/*
 * certutil.exe: the certificates HTTPS and the Wi-Fi sign-in trust and use
 *
 *   certutil [-store]                       the trusted root certificates
 *   certutil -store my                      the personal ones, each with its key
 *   certutil -addstore root FILE            trust the CA certificate(s) in FILE (PEM or DER)
 *   certutil -delstore root|my NAME         stop trusting an imported root, or take a
 *                                           personal certificate and its key away (NAME:
 *                                           its name, or its SHA-1 thumbprint)
 *   certutil [-p PASSWORD] -importpfx FILE  a PKCS #12 file's certificate and key into
 *                                           the personal store
 *
 * The stores are the machine's (wlansvc/certs.h); changing them takes an
 * administrator.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wlansvc/certs.h"

#define CERT_FILE_MAX (1u << 20)                /* the largest file */
#define ROOTS "Trusted Root Certification Authorities"

static int is(const char *a, const char *b)
{
    if (*a == '/') a++;                         /* (either sign, as Windows' takes) */
    else if (*a == '-') a++;
    else if (*b == '-') return 0;
    if (*b == '-') b++;
    return !_stricmp(a, b);
}

static int word(const char *a, const char *b) { return !_stricmp(a, b); }

static int failed(const char *what, const char *why)
{
    printf("CertUtil: -%s command FAILED: %s\n", what, why);
    if (!strcmp(why, "Access is denied.")) puts("The requested operation requires elevation: run it with sudo.");
    return 1;
}

static int usage(const char *text) { printf("Usage: %s\n", text); return 1; }

/* The whole of a file, for free(); NULL after saying why not */
static void *load(const char *path, unsigned *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { puts("The system cannot find the file specified."); return NULL; }
    unsigned char *buf = malloc(CERT_FILE_MAX + 1);
    size_t n = buf ? fread(buf, 1, CERT_FILE_MAX + 1, f) : 0;
    fclose(f);
    if (!n || n > CERT_FILE_MAX) {
        puts(n ? "The file is too large to be a certificate's." : "The file could not be read.");
        free(buf);
        return NULL;
    }
    *size = (unsigned)n;
    return buf;
}

static int list_roots(void)
{
    mbedtls_x509_crt roots;
    int builtin, n = 0, all = CertRoots(&roots, &builtin);
    puts(ROOTS ":");
    for (const mbedtls_x509_crt *c = &roots; c && c->raw.len; c = c->next, n++) {
        char name[72];
        CertName(c, name, sizeof(name));
        printf("  %3d  %s%s\n", n + 1, name[0] ? name : "(unnamed)", n >= builtin ? "  [imported]" : "");
    }
    mbedtls_x509_crt_free(&roots);
    printf("%d trusted roots (%d built in from the Mozilla CA list, %d imported).\n", all, builtin, all - builtin);
    return 0;
}

static int list_personal(void)
{
    static Personal list[PERSONAL_MAX];
    int n = CertPersonal(list);
    puts("Personal (My):");
    for (int i = 0; i < n; i++)
        printf("  %3d  %s  (issued by %s; private key present)\n", i + 1, list[i].name[0] ? list[i].name : "(unnamed)",
               list[i].issuer[0] ? list[i].issuer : "?");
    printf("%d certificate%s. CertUtil: -store command completed successfully.\n", n, n == 1 ? "" : "s");
    return 0;
}

/* Programs with their own TLS (NetSurf) read the trusted roots as files */
static void copy_to_store_folder(const void *data, unsigned size)
{
    char dir[MAX_PATH], path[MAX_PATH + 32];
    UINT n = GetSystemDirectoryA(dir, sizeof(dir));
    if (!n || n + 12 >= sizeof(dir)) return;
    strcat(dir, "\\CertStore");
    CreateDirectoryA(dir, NULL);
    for (int i = 1; i < 10000; i++) {
        snprintf(path, sizeof(path), "%s\\root%d.crt", dir, i);
        HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS) continue;
            return;
        }
        DWORD done;
        WriteFile(f, data, size, &done, NULL);
        CloseHandle(f);
        return;
    }
}

static int add_roots(const char *path)
{
    unsigned size;
    char err[128];
    void *data = load(path, &size);
    if (!data) return 1;
    int n = CertAddRoots(data, size, err, sizeof(err));
    if (n) {
        printf("Added %d certificate%s to the " ROOTS " store.\n", n, n == 1 ? "" : "s");
        copy_to_store_folder(data, size);
        puts("CertUtil: -addstore command completed successfully.");
    }
    free(data);
    return n ? 0 : failed("addstore", err);
}

/* (Windows asks for the password when -p is not given; here it may follow the file) */
static int import_pfx(int argc, char **argv)
{
    const char *password = NULL, *file = NULL;
    int cmd = 0;
    for (int i = 1; i < argc; i++) {
        if (is(argv[i], "-p") && i + 1 < argc) password = argv[++i];
        else if (is(argv[i], "-importpfx")) cmd = 1;
        else if (cmd && !file && (word(argv[i], "my") || is(argv[i], "-user") || is(argv[i], "-f"))) continue;
        else if (cmd && !file) file = argv[i];
        else if (cmd && !password) password = argv[i];
        else { file = NULL; break; }
    }
    if (!file) return usage("certutil [-p PASSWORD] -importpfx <file.pfx>");
    unsigned size;
    char name[72], err[128];
    void *data = load(file, &size);
    if (!data) return 1;
    int ok = CertImportPfx(data, size, password ? password : "", name, sizeof(name), err, sizeof(err));
    SecureZeroMemory(data, size);
    free(data);
    if (!ok) return failed("importPFX", err);
    printf("Certificate \"%s\" added to the personal store (My) with its private key.\n", name[0] ? name : "?");
    puts("CertUtil: -importPFX command completed successfully.");
    return 0;
}

static int delete_from(int argc, char **argv)
{
    int a = 2;
    if (a < argc && is(argv[a], "-user")) a++;
    int root = a < argc && word(argv[a], "root"), my = a < argc && word(argv[a], "my");
    if ((!root && !my) || a + 2 != argc) return usage("certutil -delstore root|my <name or SHA-1 thumbprint>");
    const char *store = root ? ROOTS : "personal (My)";
    char name[72], err[128];
    int n = (root ? CertDeleteRoots : CertDeletePersonal)(argv[a + 1], name, sizeof(name), err, sizeof(err));
    if (!n) return failed("delstore", err);
    if (n == 1) printf("Deleted certificate \"%s\" from the %s store.\n", name[0] ? name : "?", store);
    else printf("Deleted %d certificates from the %s store.\n", n, store);
    puts("CertUtil: -delstore command completed successfully.");
    return 0;
}

int main(int argc, char **argv)
{
    if (!CertInit()) { puts("CertUtil: the cryptography library did not start."); return 1; }
    for (int i = 1; i < argc; i++)
        if (is(argv[i], "-importpfx")) return import_pfx(argc, argv);
    if (argc == 1 || (argc == 2 && is(argv[1], "-store"))) return list_roots();
    if (is(argv[1], "-store")) return word(argv[2], "my") ? list_personal() : list_roots();
    if (is(argv[1], "-delstore")) return delete_from(argc, argv);
    if (is(argv[1], "-addstore")) {
        int a = argc > 2 && (is(argv[2], "-f") || is(argv[2], "-user")) ? 3 : 2;
        if (a + 2 != argc || !word(argv[a], "root")) return usage("certutil -addstore root <file.crt>");
        return add_roots(argv[a + 1]);
    }
    return usage("certutil [-store [my]] | certutil -addstore root <file> | certutil -delstore root|my <name> | "
                 "certutil [-p PASSWORD] -importpfx <file.pfx>");
}
