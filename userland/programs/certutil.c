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
 * The stores are the kernel's (novasys.h's SYSTEM_CTL_CERT); changing them
 * takes an administrator.
 */
#include <windows.h>
#include <winternl.h>
#include <novasys.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static int call(NovaSysCert *c, unsigned op)
{
    c->op = op;
    return NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_CERT, c) != 0;
}

static int failed(const char *what, const NovaSysCert *c)
{
    printf("CertUtil: -%s command FAILED: %s\n", what, c->error[0] ? c->error : "Access is denied.");
    if (!strcmp(c->error, "Access is denied."))
        puts("The requested operation requires elevation: run it with sudo.");
    return 1;
}

static int usage(const char *text) { printf("Usage: %s\n", text); return 1; }

/* The whole of a file, for free(); NULL after saying why not */
static void *load(const char *path, unsigned *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { puts("The system cannot find the file specified."); return NULL; }
    unsigned char *buf = malloc(NOVASYS_CERT_MAX + 1);
    size_t n = buf ? fread(buf, 1, NOVASYS_CERT_MAX + 1, f) : 0;
    fclose(f);
    if (!n || n > NOVASYS_CERT_MAX) {
        puts(n ? "The file is too large to be a certificate's." : "The file could not be read.");
        free(buf);
        return NULL;
    }
    *size = (unsigned)n;
    return buf;
}

static int list_roots(void)
{
    NovaSysCert c = { 0 };
    int imported = 0, n = 0;
    puts(ROOTS ":");
    for (; c.index = (unsigned)n, call(&c, NOVASYS_CERT_ROOT); n++) {
        printf("  %3d  %s%s\n", n + 1, c.name[0] ? c.name : "(unnamed)", c.count ? "  [imported]" : "");
        imported += c.count != 0;
    }
    printf("%d trusted roots (%d built in from the Mozilla CA list, %d imported).\n", n, n - imported, imported);
    return 0;
}

static int list_personal(void)
{
    NovaSysCert c = { 0 };
    int n = 0;
    puts("Personal (My):");
    for (unsigned i = 0; c.index = i, call(&c, NOVASYS_CERT_PERSONAL); i++) {
        if (!c.name[0]) continue;               /* (removed) */
        printf("  %3d  %s  (issued by %s; private key present)\n", ++n, c.name, c.issuer[0] ? c.issuer : "?");
    }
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
    NovaSysCert c = { 0 };
    void *data = load(path, &c.size);
    if (!data) return 1;
    c.data = (unsigned long long)(ULONG_PTR)data;
    int ok = call(&c, NOVASYS_CERT_ADD_ROOTS);
    if (ok) {
        printf("Added %u certificate%s to the " ROOTS " store.\n", c.count, c.count == 1 ? "" : "s");
        copy_to_store_folder(data, c.size);
        puts("CertUtil: -addstore command completed successfully.");
    }
    free(data);
    return ok ? 0 : failed("addstore", &c);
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
    NovaSysCert c = { 0 };
    void *data = load(file, &c.size);
    if (!data) return 1;
    c.data = (unsigned long long)(ULONG_PTR)data;
    snprintf(c.id, sizeof(c.id), "%s", password ? password : "");
    int ok = call(&c, NOVASYS_CERT_ADD_PERSONAL);
    SecureZeroMemory(data, c.size);
    SecureZeroMemory(c.id, sizeof(c.id));
    free(data);
    if (!ok) return failed("importPFX", &c);
    printf("Certificate \"%s\" added to the personal store (My) with its private key.\n", c.name[0] ? c.name : "?");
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
    NovaSysCert c = { 0 };
    snprintf(c.id, sizeof(c.id), "%s", argv[a + 1]);
    if (!call(&c, root ? NOVASYS_CERT_DELETE_ROOTS : NOVASYS_CERT_DELETE_PERSONAL)) return failed("delstore", &c);
    if (c.count == 1) printf("Deleted certificate \"%s\" from the %s store.\n", c.name[0] ? c.name : "?", store);
    else printf("Deleted %u certificates from the %s store.\n", c.count, store);
    puts("CertUtil: -delstore command completed successfully.");
    return 0;
}

int main(int argc, char **argv)
{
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
