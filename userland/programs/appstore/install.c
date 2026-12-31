/*
 * install.c — see install.h
 */
#include <windows.h>
#include <winsec.h>
#include <stddef.h>
#include <stdio.h>
#include <wchar.h>
#include "install.h"


bool exists(const char *path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }
bool is_dir(const char *path)
{
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

void make_dirs(const char *path)
{
    char p[MAX_PATH];
    snprintf(p, sizeof(p), "%s", path);
    for (char *s = p + 3; *s; s++)
        if (*s == '\\') { *s = 0; CreateDirectoryA(p, NULL); *s = '\\'; }
    CreateDirectoryA(p, NULL);
}

/* Call @fn with each entry of folder @dir */
static void each(const char *dir, void (*fn)(const char *path))
{
    char pat[MAX_PATH], sub[MAX_PATH];
    WIN32_FIND_DATAA fd;
    snprintf(pat, sizeof(pat), "%s\\*", dir);
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        snprintf(sub, sizeof(sub), "%s\\%s", dir, fd.cFileName);
        fn(sub);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static void delete_entry(const char *path) { delete_tree(path); }
bool delete_tree(const char *path)
{
    if (!is_dir(path)) return DeleteFileA(path) || !exists(path);
    each(path, delete_entry);
    return RemoveDirectoryA(path) || !exists(path);
}

bool ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    return n >= e && !_stricmp(s + n - e, ext);
}

bool save_file(const char *path, const void *data, size_t len)
{
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof(tmp), "%s", path);
    char *leaf = strrchr(tmp, '\\');
    if (leaf) { *leaf = 0; make_dirs(tmp); }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    HANDLE f = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(f, data, (DWORD)len, &wrote, NULL) && wrote == len;
    CloseHandle(f);
    if (ok && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileA(tmp);
    return false;
}

/* -----------------------------------------------------------------------
 * Finding a program
 * ----------------------------------------------------------------------- */
/* Walk the '\'-separated @p from folder @base; a component ending in '*'
 * matches the folders with that prefix, and a "**" component any folders */
static bool walk(const char *base, const char *p, char *found, int depth)
{
    while (*p == '\\') p++;
    if (!*p) { snprintf(found, MAX_PATH, "%s", base); return exists(base); }
    char comp[MAX_PATH], sub[MAX_PATH];
    int len = 0;
    while (p[len] && p[len] != '\\' && len < MAX_PATH - 1) { comp[len] = p[len]; len++; }
    comp[len] = 0;
    const char *rest = p + len;
    bool any = !strcmp(comp, "**");
    if (any || (len && comp[len - 1] == '*')) {
        if (any && walk(base, rest, found, depth)) return true;      /* no folder at all */
        if (depth >= 6) return false;
        WIN32_FIND_DATAA fd;
        snprintf(sub, sizeof(sub), "%s\\*", base);
        HANDLE h = FindFirstFileA(sub, &fd);
        if (h == INVALID_HANDLE_VALUE) return false;
        bool ok = false;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
            if (!any && _strnicmp(fd.cFileName, comp, (size_t)len - 1)) continue;
            snprintf(sub, sizeof(sub), "%s\\%s", base, fd.cFileName);
            ok = walk(sub, any ? p : rest, found, depth + 1);        /* (any: or one more, then again) */
        } while (!ok && FindNextFileA(h, &fd));
        FindClose(h);
        return ok;
    }
    snprintf(sub, sizeof(sub), "%s\\%s", base, comp);
    return walk(sub, rest, found, depth);
}

bool store_program(const StoreApp *a, char *exe)
{
    return a->exe && walk(a->exe[0] == '\\' ? "C:" : "C:\\Programs", a->exe, exe, 0) && !is_dir(exe);
}

bool store_installed(const StoreApp *a, char *exe)
{
    char tmp[MAX_PATH];
    if (!exe) exe = tmp;
    if (a->exe) return store_program(a, exe);
    if (a->kind != KIND_PORTABLE) return false;
    snprintf(exe, MAX_PATH, "C:\\Downloads\\%s", a->file);
    return exists(exe);
}

/* -----------------------------------------------------------------------
 * Records
 * ----------------------------------------------------------------------- */
#define FIELD(name, member) { name, offsetof(Record, member), sizeof(((Record *)0)->member) }
static const struct { const char *name; size_t at, cap; } g_fields[] = {
    FIELD("Version", version),              /* (the one a record must have) */
    FIELD("Name", name), FIELD("Publisher", publisher), FIELD("Source", source), FIELD("InstallerType", type),
    FIELD("InstallLocation", location), FIELD("UninstallKey", arp), FIELD("Command", command),
};
#define N_FIELDS (sizeof(g_fields) / sizeof(g_fields[0]))

static void record_key(const char *id, char key[200]) { snprintf(key, 200, STORE_PACKAGES_KEY "\\%s", id); }

bool record_read(const char *id, Record *r)
{
    char key[200];
    record_key(id, key);
    memset(r, 0, sizeof(*r));
    for (size_t i = 0; i < N_FIELDS; i++) {
        char *to = (char *)r + g_fields[i].at;
        DWORD n = (DWORD)g_fields[i].cap;
        if (RegGetValueA(HKEY_LOCAL_MACHINE, key, g_fields[i].name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, NULL, to, &n)) {
            *to = 0;
            if (!i) return false;
        }
    }
    snprintf(r->id, sizeof(r->id), "%s", id);
    return true;
}

bool record_write(const Record *r)
{
    char key[200];
    HKEY k;
    record_key(r->id, key);
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL)) return false;
    for (size_t i = 0; i < N_FIELDS; i++) {
        const char *v = (const char *)r + g_fields[i].at;
        RegSetValueExA(k, g_fields[i].name, 0, REG_SZ, (const BYTE *)v, (DWORD)strlen(v) + 1);
    }
    RegCloseKey(k);
    return true;
}

void record_delete(const char *id)
{
    char key[200];
    record_key(id, key);
    RegDeleteTreeA(HKEY_LOCAL_MACHINE, key);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, key);
}

void store_record(const StoreApp *a, Record *r)
{
    memset(r, 0, sizeof(*r));
    store_app_id(a, r->id, sizeof(r->id));
    snprintf(r->name, sizeof(r->name), "%s", a->name);
    snprintf(r->publisher, sizeof(r->publisher), "%s", a->publisher);
    snprintf(r->version, sizeof(r->version), "%s", a->version ? a->version : "Unknown");
    snprintf(r->source, sizeof(r->source), "novaos");
    snprintf(r->type, sizeof(r->type), "%s", a->kind == KIND_ARCHIVE ? "archive" : a->kind == KIND_PORTABLE ? "portable" : "setup");
    if (a->kind == KIND_ARCHIVE && a->system) snprintf(r->location, sizeof(r->location), "C:\\Windows\\System32");
    else if (a->kind == KIND_ARCHIVE) snprintf(r->location, sizeof(r->location), "C:\\Programs\\%s", a->dest);
    else if (a->kind == KIND_PORTABLE) snprintf(r->location, sizeof(r->location), "C:\\Downloads\\%s", a->file);
}

/* -----------------------------------------------------------------------
 * Archives
 * ----------------------------------------------------------------------- */
void store_unpack_command(const StoreApp *a, const char *file, char *cmd, int cap, char *tar)
{
    static const struct { const char *ext; int cut; const char *put; } layers[] = {
        { ".tar.gz", 3, "" }, { ".tgz", 2, "ar" }, { ".tar.zst", 4, "" }, { ".tzst", 3, "ar" },
    };
    *tar = 0;
    for (int i = 0; i < 4; i++) {
        if (!ends_with(file, layers[i].ext)) continue;
        int n = (int)strlen(file);
        const char *leaf = strrchr(file, '\\');
        snprintf(tar, STORE_PATH, "%.*s%s", n - layers[i].cut, file, layers[i].put);
        snprintf(cmd, (size_t)cap, "7z x \"%s\" \"-o%.*s\" -y", file, leaf ? (int)(leaf - file) : 0, file);
        return;
    }
    int n = snprintf(cmd, (size_t)cap, "7z x \"%s\" \"-oC:\\Programs\\%s\" -y", file, a->dest);
    for (const char *c = a->system; c && *c && n < cap - 2; ) {      /* the files, less any ">name" */
        if (*c == '>') { while (*c && *c != ' ') c++; continue; }
        if (c == a->system) cmd[n++] = ' ';
        cmd[n++] = *c++;
    }
    cmd[n] = 0;
}

static void remove_empty(const char *dir)
{
    if (!is_dir(dir)) return;
    each(dir, remove_empty);
    RemoveDirectoryA(dir);                                  /* (not one that still holds something) */
}

void move_system_files(const StoreApp *a)
{
    char list[512], line[MAX_PATH + 80];
    snprintf(list, sizeof(list), "%s", a->system);
    for (char *f = list, *next; f && *f; f = next) {
        next = strchr(f, ' ');
        if (next) *next++ = 0;
        char *as = strchr(f, '>');                          /* "path>name": installed as name */
        if (as) *as++ = 0;
        char path[MAX_PATH], to[MAX_PATH];
        snprintf(path, sizeof(path), "C:\\Programs\\%s\\%s", a->dest, f);
        const char *leaf = strrchr(f, '\\');
        bool x86 = !strncmp(f, "x86\\", 4) || !strncmp(f, "x32\\", 4) || strstr(f, "\\x86\\") || strstr(f, "\\x32\\")
                || strstr(f, "\\Win32\\");                  /* (OpenAL Soft's bin\Win32) */
        if (!leaf || !exists(path) || is_dir(path)) continue;
        const char *name = as ? as : leaf + 1;
        snprintf(to, sizeof(to), "C:\\Windows\\%s\\%s", x86 ? "SysWOW64" : "System32", name);
        if (!MoveFileExA(path, to, MOVEFILE_REPLACE_EXISTING)) {
            snprintf(line, sizeof(line), "[STORE] Could not move %s into the system folder\n", path);
            OutputDebugStringA(line);
            continue;
        }
        HKEY k;
        if (strstr(name, "_icd.") && ends_with(name, ".json") &&       /* a Vulkan driver, as its installer registers it */
            !RegCreateKeyExA(HKEY_LOCAL_MACHINE, x86 ? "SOFTWARE\\WOW6432Node\\Khronos\\Vulkan\\Drivers"
                                                     : "SOFTWARE\\Khronos\\Vulkan\\Drivers",
                             0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL)) {
            DWORD zero = 0;
            RegSetValueExA(k, to, 0, REG_DWORD, (const BYTE *)&zero, sizeof(zero));
            RegCloseKey(k);
        }
    }
    char top[MAX_PATH];
    snprintf(top, sizeof(top), "C:\\Programs\\%s", a->dest);
    remove_empty(top);
}

bool share_folder(const char *dir)
{
    /* SYSTEM and Administrators: all; signed-in users: change; Users: read, as C:\ has it */
    PSECURITY_DESCRIPTOR sd = NULL;
    PACL dacl = NULL;
    BOOL has = FALSE, dflt = FALSE;
    WCHAR w[MAX_PATH];
    if (!MultiByteToWideChar(CP_UTF8, 0, dir, -1, w, MAX_PATH)) return false;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;AU)(A;OICI;0x1200a9;;;BU)", SDDL_REVISION_1, &sd, NULL)) return false;
    bool ok = GetSecurityDescriptorDacl(sd, &has, &dacl, &dflt) && has &&
              !SetNamedSecurityInfoW(w, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                     NULL, NULL, dacl, NULL);
    LocalFree(sd);
    return ok;
}

#define ENV_KEY L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment"
int system_path(const StoreApp *a, bool add)
{
    if (!a->path || a->kind != KIND_ARCHIVE) return 0;
    WCHAR old[1024], out[1024 + MAX_PATH], dir[MAX_PATH];
    char d[MAX_PATH];
    snprintf(d, sizeof(d), "C:\\Programs\\%s", a->path);
    int dn = MultiByteToWideChar(CP_UTF8, 0, d, -1, dir, MAX_PATH) - 1;
    HKEY k;
    if (dn <= 0 || RegOpenKeyExW(HKEY_LOCAL_MACHINE, ENV_KEY, 0, KEY_READ | KEY_SET_VALUE, &k)) return -1;
    DWORD type = REG_EXPAND_SZ, len = sizeof(old) - sizeof(WCHAR);
    LSTATUS st = RegQueryValueExW(k, L"Path", NULL, &type, (BYTE *)old, &len);
    if (st == ERROR_FILE_NOT_FOUND) { len = 0; type = REG_EXPAND_SZ; }
    else if (st || (type != REG_SZ && type != REG_EXPAND_SZ)) { RegCloseKey(k); return -1; }
    int n = (int)(len / sizeof(WCHAR)), o = 0, r = 0;
    while (n > 0 && !old[n - 1]) n--;
    bool found = false;
    for (int i = 0; i <= n;) {                              /* each entry: kept, or the one to remove */
        int j = i;
        while (j < n && old[j] != L';') j++;
        int e = j;
        if (e > i && old[e - 1] == L'\\') e--;
        bool same = e - i == dn && !_wcsnicmp(old + i, dir, (size_t)dn);
        found |= same;
        if (j > i && !(same && !add)) {
            if (o) out[o++] = L';';
            memcpy(out + o, old + i, (size_t)(j - i) * sizeof(WCHAR));
            o += j - i;
        }
        i = j + 1;
    }
    if (add ? !found : found) {
        if (add && o + 1 + dn > 1000) r = -1;               /* (what a new process's environment takes of it) */
        else {
            if (add) {
                if (o) out[o++] = L';';
                memcpy(out + o, dir, (size_t)dn * sizeof(WCHAR));
                o += dn;
            }
            out[o++] = 0;
            r = RegSetValueExW(k, L"Path", 0, type, (const BYTE *)out, (DWORD)o * sizeof(WCHAR)) ? -1 : 1;
        }
    }
    RegCloseKey(k);
    return r;
}
