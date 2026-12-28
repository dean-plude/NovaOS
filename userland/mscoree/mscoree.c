/*
 * mscoree.dll — starts .NET Framework programs on Wine Mono
 *
 * A .NET Framework program (KeePass 2, Greenshot, many older utilities) is
 * an IL image whose entry point jumps to mscoree's _CorExeMain, as on
 * Windows before XP.  NovaOS has no CLR of its own: _CorExeMain hands the
 * program to Mono, from the App Store's "Wine Mono" (its MSI installs
 * C:\Windows\mono\mono-2.0, with libmono for both architectures and the
 * framework's assemblies), as Wine's mscoree does:
 *
 *   load mono-2.0\bin\libmono-2.0-x86_64.dll (x86: -x86.dll)
 *   mono_set_dirs(mono-2.0\lib, mono-2.0\etc), mono_config_parse
 *   mono_jit_init_version(program name, "v4.0.30319")
 *   its GAC searched through the preload hook Wine Mono gives its host
 *   the program's .config as the domain's configuration
 *   open the program's image, mono_jit_exec it, wait for its threads
 *
 * Without Wine Mono a program says so in a message box and exits.  The
 * hosting interfaces (CLRCreateInstance, CorBindToRuntimeEx) are not
 * provided yet: they answer E_NOTIMPL / CLR_E_SHIM_RUNTIME.
 */

#include <windows.h>

#define EXPORT __declspec(dllexport)

typedef void MonoDomain, MonoAssembly, MonoImage, MonoAssemblyName;
typedef MonoAssembly *(__cdecl *PreloadFn)(MonoAssemblyName *, char **, int *, void *);

static HMODULE mono;
static void (__cdecl *p_mono_set_dirs)(const char *, const char *);
static void (__cdecl *p_mono_config_parse)(const char *);
static MonoDomain *(__cdecl *p_mono_jit_init_version)(const char *, const char *);
static void (__cdecl *p_mono_domain_set_config)(MonoDomain *, const char *, const char *);
static MonoImage *(__cdecl *p_mono_image_open_from_module_handle)(HMODULE, char *, int, int *);
static MonoImage *(__cdecl *p_mono_image_open)(const char *, int *);
static MonoAssembly *(__cdecl *p_mono_assembly_load_from)(MonoImage *, const char *, int *);
static int (__cdecl *p_mono_jit_exec)(MonoDomain *, MonoAssembly *, int, char **);
static void (__cdecl *p_mono_thread_manage)(void);
static void (__cdecl *p_mono_runtime_quit)(void);
static void (__cdecl *p_mono_set_crash_chaining)(int);
static MonoAssembly *(__cdecl *p_wine_mono_assembly_load_from_gac)(MonoAssemblyName *, int *, int);
static void (__cdecl *p_wine_mono_install_assembly_preload_hook_v2)(PreloadFn, void *);
static void (__cdecl *p_wine_mono_install_assembly_preload_hook)(PreloadFn, void *);
static char *(__cdecl *p_mono_stringify_assembly_name)(MonoAssemblyName *);
static MonoAssembly *(__cdecl *p_mono_assembly_open)(const char *, int *);
static void (__cdecl *p_mono_free)(void *);

static void say(const char *s)
{
    char b[512];
    lstrcpynA(b, "mscoree: ", sizeof b);
    lstrcpynA(b + 9, s, sizeof b - 11);
    lstrcatA(b, "\n");
    OutputDebugStringA(b);
}

static char *to_utf8(const WCHAR *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = HeapAlloc(GetProcessHeap(), 0, n > 0 ? n : 1);
    if (!s) return NULL;
    if (n <= 0) { s[0] = 0; return s; }
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

/* Wine Mono's folder: HKCU\Software\Wine\Mono RuntimePath, as Wine reads
 * it, else %WINDIR%\mono\mono-2.0 */
static BOOL has_libmono(const WCHAR *path, WCHAR *dll)
{
#ifdef _WIN64
    static const WCHAR arch[] = L"\\bin\\libmono-2.0-x86_64.dll";
#else
    static const WCHAR arch[] = L"\\bin\\libmono-2.0-x86.dll";
#endif
    lstrcpyW(dll, path);
    lstrcatW(dll, arch);
    if (GetFileAttributesW(dll) != INVALID_FILE_ATTRIBUTES) return TRUE;
    lstrcpyW(dll, path);
    lstrcatW(dll, L"\\bin\\libmono-2.0.dll");
    return GetFileAttributesW(dll) != INVALID_FILE_ATTRIBUTES;
}

static BOOL mono_path(WCHAR *path, WCHAR *dll)
{
    HKEY k;
    DWORD type, size = MAX_PATH * sizeof(WCHAR);
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Wine\\Mono", 0, KEY_READ, &k)) {
        LONG r = RegQueryValueExW(k, L"RuntimePath", NULL, &type, (BYTE *)path, &size);
        RegCloseKey(k);
        if (!r && type == REG_SZ && has_libmono(path, dll)) return TRUE;
    }
    GetWindowsDirectoryW(path, MAX_PATH);
    lstrcatW(path, L"\\mono\\mono-2.0");
    return has_libmono(path, dll);
}

/* Wine Mono's libmono leaves its own GAC (mono-2.0\\lib\\mono\\gac) to
 * its host, as Wine's mscoree searches it: an assembly the program
 * references by strong name (System, System.Core ...) is looked up there
 * before the program's own folder */
#define WINE_PRELOAD_SET_GAC 4

/* "Name, Version=a.b.c.d, Culture=neutral, PublicKeyToken=..." -> its parts */
static BOOL name_part(const char *s, const char *key, char *out, int cap)
{
    int kl = lstrlenA(key);
    const char *p = s;
    out[0] = 0;
    for (; *p; p++) {
        int i = 0;
        while (i < kl && p[i] == key[i]) i++;
        if (i == kl) break;
    }
    if (!*p) return FALSE;
    p += kl;
    int n = 0;
    while (*p && *p != ',' && *p != ' ' && n < cap - 1) out[n++] = *p++;
    out[n] = 0;
    return n > 0;
}

/* The Windows GAC, where Wine Mono's installer puts the assemblies it
 * doesn't keep in Mono's (System.Windows.Forms, WPF ...), as fusion lays
 * it out: %WINDIR%\Microsoft.NET\assembly\GAC_MSIL|GAC_32|GAC_64\
 * Name\v4.0_Version_Culture_Token\Name.dll, and the 2.0 GAC,
 * %WINDIR%\assembly\GAC_MSIL...\Name\Version_Culture_Token\Name.dll */
static MonoAssembly *windows_gac(MonoAssemblyName *aname)
{
    if (!p_mono_stringify_assembly_name || !p_mono_assembly_open) return NULL;
    char *full = p_mono_stringify_assembly_name(aname);
    if (!full) return NULL;
    char name[256], ver[64], cul[64], tok[64], win[MAX_PATH], path[MAX_PATH * 2];
    int n = 0;
    while (full[n] && full[n] != ',' && n < 255) { name[n] = full[n]; n++; }
    name[n] = 0;
    BOOL ok = name[0] && name_part(full, "Version=", ver, sizeof ver) && name_part(full, "PublicKeyToken=", tok, sizeof tok) &&
              lstrcmpiA(tok, "null");
    name_part(full, "Culture=", cul, sizeof cul);
    if (!cul[0] || !lstrcmpiA(cul, "neutral")) cul[0] = 0;
    if (p_mono_free) p_mono_free(full);
    if (!ok) return NULL;
    GetWindowsDirectoryA(win, MAX_PATH);
    static const char *const kinds[] = { "GAC_MSIL", sizeof(void *) == 8 ? "GAC_64" : "GAC_32" };
    for (int v4 = 1; v4 >= 0; v4--)
        for (int k = 0; k < 2; k++) {
            wsprintfA(path, v4 ? "%s\\Microsoft.NET\\assembly\\%s\\%s\\v4.0_%s_%s_%s\\%s.dll"
                               : "%s\\assembly\\%s\\%s\\%s_%s_%s\\%s.dll",
                      win, kinds[k], name, ver, cul, tok, name);
            if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) continue;
            int status = 0;
            MonoAssembly *a = p_mono_assembly_open(path, &status);
            if (a) return a;
        }
    return NULL;
}

/* Mono's framework folder (mono-2.0\\lib\\mono\\4.5, and its Facades):
 * the files Wine Mono's installer links its GAC entries to, for one
 * whose link is missing (System.Windows.Forms) */
static char g_lib[MAX_PATH * 3];
static MonoAssembly *framework_dir(MonoAssemblyName *aname)
{
    if (!p_mono_stringify_assembly_name || !p_mono_assembly_open || !g_lib[0]) return NULL;
    char *full = p_mono_stringify_assembly_name(aname);
    if (!full) return NULL;
    char name[256], tok[64], path[MAX_PATH * 4];
    int n = 0;
    while (full[n] && full[n] != ',' && n < 255) { name[n] = full[n]; n++; }
    name[n] = 0;
    BOOL strong = name_part(full, "PublicKeyToken=", tok, sizeof tok) && lstrcmpiA(tok, "null");
    if (p_mono_free) p_mono_free(full);
    if (!name[0] || !strong) return NULL;               /* (the program's own assemblies: Mono finds them) */
    static const char *const sub[] = { "\\mono\\4.5\\", "\\mono\\4.5\\Facades\\" };
    for (int i = 0; i < 2; i++) {
        wsprintfA(path, "%s%s%s.dll", g_lib, sub[i], name);
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) continue;
        int status = 0;
        MonoAssembly *a = p_mono_assembly_open(path, &status);
        if (a) return a;
    }
    return NULL;
}

static MonoAssembly *__cdecl preload_v2(MonoAssemblyName *name, char **paths, int *flags, void *user)
{
    (void)paths; (void)user;
    int status = 0;
    MonoAssembly *a = windows_gac(name);
    if (!a && p_wine_mono_assembly_load_from_gac) a = p_wine_mono_assembly_load_from_gac(name, &status, 0);
    if (!a) a = framework_dir(name);
    if (a && flags) *flags |= WINE_PRELOAD_SET_GAC;
    return a;
}
static MonoAssembly *__cdecl preload_v1(MonoAssemblyName *name, char **paths, int *halt, void *user)
{
    int flags = 0;
    (void)halt;
    return preload_v2(name, paths, &flags, user);
}

static BOOL load_mono(void)
{
    WCHAR path[MAX_PATH], dll[MAX_PATH + 32], dir[MAX_PATH + 8];
    char *lib, *etc;
    if (mono) return TRUE;
    if (!mono_path(path, dll)) { say("Wine Mono is not installed"); return FALSE; }
    mono = LoadLibraryW(dll)       /* (its own DLLs come from its folder) */;
    if (!mono) {
        char m[64];
        wsprintfA(m, "libmono did not load (error %lu)", GetLastError());
        say(m);
        return FALSE;
    }
#define GET(x) (*(FARPROC *)&p_##x = GetProcAddress(mono, #x))
    GET(mono_set_dirs); GET(mono_config_parse); GET(mono_jit_init_version); GET(mono_domain_set_config);
    GET(mono_image_open_from_module_handle); GET(mono_image_open); GET(mono_assembly_load_from);
    GET(mono_jit_exec); GET(mono_thread_manage); GET(mono_runtime_quit); GET(mono_set_crash_chaining);
    GET(wine_mono_assembly_load_from_gac); GET(wine_mono_install_assembly_preload_hook_v2);
    GET(wine_mono_install_assembly_preload_hook);
    GET(mono_stringify_assembly_name); GET(mono_assembly_open); GET(mono_free);
#undef GET
    if (!p_mono_set_dirs || !p_mono_config_parse || !p_mono_jit_init_version || !p_mono_assembly_load_from ||
        !p_mono_jit_exec || (!p_mono_image_open_from_module_handle && !p_mono_image_open)) {
        say("libmono lacks a function it needs");
        FreeLibrary(mono);
        mono = NULL;
        return FALSE;
    }
    if (p_mono_set_crash_chaining) p_mono_set_crash_chaining(1);
    lstrcpyW(dir, path); lstrcatW(dir, L"\\lib");
    lib = to_utf8(dir);
    if (lib) lstrcpynA(g_lib, lib, sizeof g_lib);
    lstrcpyW(dir, path); lstrcatW(dir, L"\\etc");
    etc = to_utf8(dir);
    p_mono_set_dirs(lib, etc);
    p_mono_config_parse(NULL);
    if (p_wine_mono_install_assembly_preload_hook_v2) p_wine_mono_install_assembly_preload_hook_v2(preload_v2, NULL);
    else if (p_wine_mono_install_assembly_preload_hook) p_wine_mono_install_assembly_preload_hook(preload_v1, NULL);
    else say("libmono has no assembly preload hook: its GAC is not searched");
    return TRUE;
}

/* argv in UTF-8, by Windows' command line rules (CommandLineToArgvW's) */
static char **utf8_args(int *argc)
{
    const WCHAR *c = GetCommandLineW();
    int len = lstrlenW(c), n = 0;
    WCHAR *buf = HeapAlloc(GetProcessHeap(), 0, (len + 1) * sizeof(WCHAR) * 2);
    WCHAR **wv = HeapAlloc(GetProcessHeap(), 0, (len + 2) * sizeof(WCHAR *));
    WCHAR *o = buf;
    if (!buf || !wv) { *argc = 0; return NULL; }
    /* the program's name: up to the next space, or between quotes */
    while (*c == ' ' || *c == '\t') c++;
    wv[n++] = o;
    if (*c == '"') { c++; while (*c && *c != '"') *o++ = *c++; if (*c) c++; }
    else while (*c && *c != ' ' && *c != '\t') *o++ = *c++;
    *o++ = 0;
    for (;;) {
        while (*c == ' ' || *c == '\t') c++;
        if (!*c) break;
        wv[n++] = o;
        BOOL quoted = FALSE;
        while (*c && (quoted || (*c != ' ' && *c != '\t'))) {
            int bs = 0;
            while (*c == '\\') { bs++; c++; }
            if (*c == '"') {
                for (int i = 0; i < bs / 2; i++) *o++ = '\\';
                if (bs % 2) { *o++ = '"'; c++; }
                else if (quoted && c[1] == '"') { *o++ = '"'; c += 2; }
                else { quoted = !quoted; c++; }
            } else {
                for (int i = 0; i < bs; i++) *o++ = '\\';
                if (*c && (quoted || (*c != ' ' && *c != '\t'))) *o++ = *c++;
            }
        }
        *o++ = 0;
    }
    char **v = HeapAlloc(GetProcessHeap(), 0, (n + 1) * sizeof(char *));
    for (int i = 0; i < n; i++) v[i] = to_utf8(wv[i]);
    v[n] = NULL;
    *argc = n;
    return v;
}

EXPORT __int32 WINAPI _CorExeMain(void)
{
    WCHAR file[MAX_PATH], cfg[MAX_PATH + 8];
    int argc, status = 0, code = -1;
    char **argv = utf8_args(&argc);
    GetModuleFileNameW(NULL, file, MAX_PATH);
    char *fileA = to_utf8(file);
    if (!load_mono()) {
        WCHAR m[MAX_PATH + 200];
        wsprintfW(m, L"%s is a .NET Framework program. Install \"Wine Mono\" from the App Store "
                     L"(Runtimes) to run it.", file);
        MessageBoxW(NULL, m, L".NET Framework", MB_OK | MB_ICONERROR);
        ExitProcess(0xE0434352);
    }
    const WCHAR *base = file;
    for (const WCHAR *p = file; *p; p++) if (*p == '\\' || *p == '/') base = p + 1;
    char *name = to_utf8(base);
    MonoDomain *domain = p_mono_jit_init_version(name, "v4.0.30319");
    if (!domain) { say("mono_jit_init_version failed"); ExitProcess((UINT)-1); }
    if (p_mono_domain_set_config) {
        lstrcpyW(cfg, file);
        lstrcatW(cfg, L".config");
        char *dirA = to_utf8(file), *cfgA = to_utf8(cfg);
        char *slash = NULL;
        for (char *p = dirA; *p; p++) if (*p == '\\') slash = p;
        if (slash) slash[1] = 0;
        p_mono_domain_set_config(domain, dirA, cfgA);
    }
    MonoImage *image = p_mono_image_open_from_module_handle
        ? p_mono_image_open_from_module_handle(GetModuleHandleW(NULL), fileA, 1, &status)
        : p_mono_image_open(fileA, &status);
    MonoAssembly *assembly = image ? p_mono_assembly_load_from(image, fileA, &status) : NULL;
    if (assembly) code = p_mono_jit_exec(domain, assembly, argc, argv);
    else {
        char m[80];
        wsprintfA(m, "the program's image did not load (status %d)", status);
        say(m);
    }
    if (p_mono_thread_manage) p_mono_thread_manage();
    if (p_mono_runtime_quit) p_mono_runtime_quit();
    ExitProcess((UINT)code);
    return code;
}

/* An IL-only DLL's entry point (Windows doesn't call it; Mono loads the
 * assembly itself) */
EXPORT BOOL WINAPI _CorDllMain(HINSTANCE h, DWORD reason, LPVOID reserved)
{
    (void)h; (void)reason; (void)reserved;
    return TRUE;
}

EXPORT HRESULT WINAPI _CorValidateImage(PVOID *base, LPCWSTR file) { (void)base; (void)file; return S_OK; }
EXPORT VOID WINAPI _CorImageUnloading(PVOID base) { (void)base; }
EXPORT VOID WINAPI CorExitProcess(int code) { ExitProcess((UINT)code); }

EXPORT HRESULT WINAPI GetCORVersion(LPWSTR buf, DWORD size, DWORD *len)
{
    static const WCHAR v[] = L"v4.0.30319";
    if (len) *len = ARRAYSIZE(v);
    if (!buf || size < ARRAYSIZE(v)) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    lstrcpyW(buf, v);
    return S_OK;
}

EXPORT HRESULT WINAPI GetCORSystemDirectory(LPWSTR buf, DWORD size, DWORD *len)
{
    WCHAR d[MAX_PATH];
    UINT n = GetWindowsDirectoryW(d, MAX_PATH);
#ifdef _WIN64
    lstrcpyW(d + n, L"\\Microsoft.NET\\Framework64\\v4.0.30319\\");
#else
    lstrcpyW(d + n, L"\\Microsoft.NET\\Framework\\v4.0.30319\\");
#endif
    DWORD need = (DWORD)lstrlenW(d) + 1;
    if (len) *len = need;
    if (!buf || size < need) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    lstrcpyW(buf, d);
    return S_OK;
}

EXPORT HRESULT WINAPI CLRCreateInstance(REFCLSID clsid, REFIID iid, void **out)
{
    (void)clsid; (void)iid;
    if (out) *out = NULL;
    return E_NOTIMPL;
}

#define CLR_E_SHIM_RUNTIME ((HRESULT)0x80131700)
EXPORT HRESULT WINAPI CorBindToRuntimeEx(LPCWSTR ver, LPCWSTR flavor, DWORD flags, REFCLSID clsid, REFIID iid, void **out)
{
    (void)ver; (void)flavor; (void)flags; (void)clsid; (void)iid;
    if (out) *out = NULL;
    return CLR_E_SHIM_RUNTIME;
}

EXPORT HRESULT WINAPI CorBindToRuntime(LPCWSTR ver, LPCWSTR flavor, REFCLSID clsid, REFIID iid, void **out)
{
    return CorBindToRuntimeEx(ver, flavor, 0, clsid, iid, out);
}
