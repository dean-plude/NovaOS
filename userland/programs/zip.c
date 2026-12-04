/* Extract a ZIP archive into a sibling directory named after the archive. */
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <zlib.h>

__declspec(dllimport) LPWSTR *WINAPI CommandLineToArgvW(LPCWSTR command, int *count);

#define CHUNK 65536
#define ZIP32_MAX UINT32_MAX

typedef enum {
    OK, BAD_ZIP, UNSUPPORTED, BAD_PATH, EXISTS, READ_ERROR, WRITE_ERROR, OUT_OF_MEMORY
} Result;

typedef struct {
    uint64_t start, end, count;
} Directory;

typedef struct {
    uint64_t packed, size, local;
    uint32_t crc;
    unsigned flags, method;
    BOOL directory;
    WCHAR name[MAX_PATH];
} Entry;

static unsigned le16(const BYTE *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const BYTE *p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }
static uint64_t le64(const BYTE *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }

static BOOL read_bytes(HANDLE file, void *data, DWORD size)
{
    DWORD got;
    return !size || (ReadFile(file, data, size, &got, NULL) && got == size);
}

static BOOL read_at(HANDLE file, uint64_t at, void *data, DWORD size)
{
    LARGE_INTEGER offset;
    offset.QuadPart = at;
    return offset.QuadPart >= 0 && SetFilePointerEx(file, offset, NULL, FILE_BEGIN) &&
           read_bytes(file, data, size);
}

static Result find_directory(HANDLE file, Directory *dir)
{
    LARGE_INTEGER size;
    if (!GetFileSizeEx(file, &size)) return READ_ERROR;
    if (size.QuadPart < 22) return BAD_ZIP;
    uint64_t length = size.QuadPart;
    DWORD bytes = length < 65535 + 22 ? (DWORD)length : 65535 + 22;
    BYTE *tail = malloc(bytes);
    if (!tail) return OUT_OF_MEMORY;
    if (!read_at(file, length - bytes, tail, bytes)) {
        free(tail);
        return READ_ERROR;
    }
    int at = (int)bytes - 22;
    for (; at >= 0; --at)
        if (le32(tail + at) == 0x06054b50 && at + 22 + le16(tail + at + 20) == bytes) break;
    if (at < 0) { free(tail); return BAD_ZIP; }
    BYTE *end = tail + at;
    BOOL split = le16(end + 4) || le16(end + 6) || le16(end + 8) != le16(end + 10);
    uint64_t count = le16(end + 10), span = le32(end + 12), start = le32(end + 16);
    uint64_t limit = length - bytes + at;
    free(tail);
    if (split) return UNSUPPORTED;

    BYTE locator[20], wide[56];
    if (limit >= sizeof(locator) && read_at(file, limit - sizeof(locator), locator, sizeof(locator)) &&
        le32(locator) == 0x07064b50) {
        uint64_t record = le64(locator + 8);
        if (le32(locator + 4) || le32(locator + 16) != 1) return UNSUPPORTED;
        if (record > limit - sizeof(locator) || limit - sizeof(locator) - record < sizeof(wide) ||
            !read_at(file, record, wide, sizeof(wide)) || le32(wide) != 0x06064b50 ||
            le64(wide + 4) < 44 || le64(wide + 4) != limit - sizeof(locator) - record - 12) return BAD_ZIP;
        if (le32(wide + 16) || le32(wide + 20) || le64(wide + 24) != le64(wide + 32)) return UNSUPPORTED;
        count = le64(wide + 32);
        span = le64(wide + 40);
        start = le64(wide + 48);
        limit = record;
    }
    if (start > limit || span > limit - start || count > span / 46) return BAD_ZIP;
    *dir = (Directory){ start, start + span, count };
    return OK;
}

/* The ZIP name must consist entirely of ordinary relative path components. */
static BOOL component_ok(const WCHAR *name, int len)
{
    if (!len || name[len - 1] == L'.' || name[len - 1] == L' ') return FALSE;
    int stem = len;
    for (int i = 0; i < len; ++i) {
        WCHAR c = name[i];
        if (c < 32 || wcschr(L":*?\"<>|", c)) return FALSE;
        if (c == L'.' && i < stem) stem = i;
    }
    while (stem && name[stem - 1] == L' ') --stem;
    if (stem >= 3 && stem <= 7) {
        WCHAR base[8];
        lstrcpynW(base, name, stem + 1);
        if (!lstrcmpiW(base, L"CON") || !lstrcmpiW(base, L"PRN") || !lstrcmpiW(base, L"AUX") ||
            !lstrcmpiW(base, L"NUL") || !lstrcmpiW(base, L"CONIN$") || !lstrcmpiW(base, L"CONOUT$"))
            return FALSE;
        if (stem == 4 && wcschr(L"123456789\u00b9\u00b2\u00b3", base[3])) {
            base[3] = 0;
            if (!lstrcmpiW(base, L"COM") || !lstrcmpiW(base, L"LPT")) return FALSE;
        }
    }
    return TRUE;
}

static BOOL decode_name(const BYTE *raw, unsigned bytes, Entry *entry)
{
    if (!bytes || memchr(raw, 0, bytes)) return FALSE;
    int n = 0;
    if (entry->flags & 0x800) {
        n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)raw, bytes,
                                entry->name, MAX_PATH - 1);
        if (!n) return FALSE;
    } else {
        /* ZIP's legacy filename encoding is IBM code page 437. */
        static const WCHAR cp437[] =
            L"ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒ"
            L"áíóúñÑªº¿⌐¬½¼¡«»░▒▓│┤╡╢╖╕╣║╗╝╜╛┐"
            L"└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀"
            L"αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■\u00a0";
        if (bytes >= MAX_PATH) return FALSE;
        for (unsigned i = 0; i < bytes; ++i) entry->name[n++] = raw[i] < 128 ? raw[i] : cp437[raw[i] - 128];
    }
    for (int i = 0; i < n; ++i)
        if (entry->name[i] == L'/') entry->name[i] = L'\\';
    if (entry->name[n - 1] == L'\\') {
        entry->directory = TRUE;
        --n;
    }
    entry->name[n] = 0;
    int start = 0;
    for (int i = 0; i <= n; ++i) {
        if (i < n && entry->name[i] != L'\\') continue;
        if (!component_ok(entry->name + start, i - start)) return FALSE;
        start = i + 1;
    }
    return TRUE;
}

static BOOL zip64_entry(HANDLE file, uint64_t at, unsigned remaining, Entry *entry)
{
    uint64_t *fields[] = { &entry->size, &entry->packed, &entry->local };
    while (remaining >= 4) {
        BYTE header[4];
        if (!read_at(file, at, header, sizeof(header))) return FALSE;
        unsigned length = le16(header + 2);
        if (length > remaining - 4) return FALSE;
        at += 4;
        if (le16(header) == 1) {
            for (unsigned i = 0; i < ARRAYSIZE(fields); ++i) {
                BYTE value[8];
                if (*fields[i] != ZIP32_MAX) continue;
                if (length < sizeof(value) || !read_at(file, at, value, sizeof(value))) return FALSE;
                *fields[i] = le64(value);
                at += sizeof(value);
                length -= sizeof(value);
            }
            return TRUE;
        }
        remaining -= 4 + length;
        at += length;
    }
    return FALSE;
}

static Result read_entry(HANDLE file, uint64_t *pos, uint64_t end, Entry *entry)
{
    BYTE h[46], raw[MAX_PATH * 4];
    uint64_t at = *pos;
    if (end - at < sizeof(h) || !read_at(file, at, h, sizeof(h)) || le32(h) != 0x02014b50) return BAD_ZIP;
    unsigned name = le16(h + 28), extra = le16(h + 30);
    uint64_t length = sizeof(h) + name + extra + le16(h + 32);
    if (end - at < length) return BAD_ZIP;
    if (le16(h + 34)) return UNSUPPORTED;
    unsigned mode = h[5] == 3 ? (le16(h + 40) & 0170000) : 0;
    if ((mode && mode != 0100000 && mode != 0040000) || (le16(h + 38) & FILE_ATTRIBUTE_REPARSE_POINT))
        return UNSUPPORTED;
    *entry = (Entry){
        .packed = le32(h + 20), .size = le32(h + 24), .local = le32(h + 42), .crc = le32(h + 16),
        .flags = le16(h + 8), .method = le16(h + 10),
        .directory = (h[38] & FILE_ATTRIBUTE_DIRECTORY) != 0 || mode == 0040000,
    };
    if ((entry->flags & 0x41) || (entry->method != 0 && entry->method != 8)) return UNSUPPORTED;
    if (name > sizeof(raw) || !read_bytes(file, raw, name) || !decode_name(raw, name, entry)) return BAD_PATH;
    if ((entry->size == ZIP32_MAX || entry->packed == ZIP32_MAX || entry->local == ZIP32_MAX) &&
        !zip64_entry(file, at + sizeof(h) + name, extra, entry)) return BAD_ZIP;
    if (entry->directory && entry->size) return BAD_ZIP;
    *pos += length;
    return OK;
}

static BOOL make_dir(const WCHAR *path)
{
    if (CreateDirectoryW(path, NULL)) return TRUE;
    DWORD attr = GetFileAttributesW(path);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) &&
           !(attr & FILE_ATTRIBUTE_REPARSE_POINT);
}

static Result extract_data(HANDLE archive, const Entry *entry, HANDLE output, BYTE *buffer)
{
    z_stream z = {0};
    BOOL deflated = entry->method == 8;
    if (deflated && inflateInit2(&z, -MAX_WBITS) != Z_OK) return OUT_OF_MEMORY;
    uint64_t left = entry->packed, space = entry->size;
    uLong crc = crc32(0, NULL, 0);
    Result result = BAD_ZIP;
    for (;;) {
        if (!z.avail_in && left) {
            unsigned chunk = left < CHUNK ? (unsigned)left : CHUNK;
            if (!read_bytes(archive, buffer, chunk)) { result = READ_ERROR; break; }
            z.next_in = buffer;
            z.avail_in = chunk;
            left -= chunk;
        }
        const BYTE *data = z.next_in;
        unsigned count = z.avail_in;
        BOOL done;
        if (deflated) {
            z.next_out = buffer + CHUNK;
            z.avail_out = CHUNK;
            int code = inflate(&z, Z_NO_FLUSH);
            if (code != Z_OK && code != Z_STREAM_END) break;
            data = buffer + CHUNK;
            count = CHUNK - z.avail_out;
            done = code == Z_STREAM_END;
        } else {
            z.avail_in = 0;
            done = !left;
        }
        if (count > space) break;
        space -= count;
        if (count) {
            DWORD written = 0;
            if (output == INVALID_HANDLE_VALUE || !WriteFile(output, data, count, &written, NULL) || written != count) {
                result = WRITE_ERROR;
                break;
            }
            crc = crc32(crc, data, count);
        }
        if (done) {
            if (!left && !z.avail_in && !space && crc == entry->crc) result = OK;
            break;
        }
    }
    if (deflated) inflateEnd(&z);
    return result;
}

static Result extract_entry(HANDLE archive, uint64_t limit, const Entry *entry,
                            WCHAR *path, int base, int final_base, BYTE *buffer)
{
    BYTE h[30];
    if (entry->local > limit || limit - entry->local < sizeof(h) ||
        !read_at(archive, entry->local, h, sizeof(h)) || le32(h) != 0x04034b50 ||
        le16(h + 8) != entry->method || (le16(h + 6) & 0x41)) return BAD_ZIP;
    uint64_t data = entry->local + sizeof(h) + le16(h + 26) + le16(h + 28);
    if (data > limit || entry->packed > limit - data || !read_at(archive, data, NULL, 0)) return BAD_ZIP;
    int length = lstrlenW(entry->name);
    if (base + 1 + length >= MAX_PATH || final_base + 1 + length >= MAX_PATH) return BAD_PATH;
    path[base] = L'\\';
    lstrcpyW(path + base + 1, entry->name);
    for (WCHAR *p = path + base + 1; *p; ++p) {
        if (*p != L'\\') continue;
        *p = 0;
        BOOL ok = make_dir(path);
        *p = L'\\';
        if (!ok) return WRITE_ERROR;
    }
    if (entry->directory && !make_dir(path)) return WRITE_ERROR;
    HANDLE output = INVALID_HANDLE_VALUE;
    if (!entry->directory) {
        output = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (output == INVALID_HANDLE_VALUE) return WRITE_ERROR;
    }
    Result result = extract_data(archive, entry, output, buffer);
    if (output != INVALID_HANDLE_VALUE) CloseHandle(output);
    return result;
}

/* Only used on the directory created for this invocation. */
static void remove_partial(WCHAR path[MAX_PATH], int base)
{
    if (base + 2 < MAX_PATH) {
        lstrcpyW(path + base, L"\\*");
        WIN32_FIND_DATAW child;
        HANDLE list = FindFirstFileW(path, &child);
        if (list != INVALID_HANDLE_VALUE) {
            do {
                int n = lstrlenW(child.cFileName);
                if (base + 1 + n >= MAX_PATH || !lstrcmpW(child.cFileName, L".") ||
                    !lstrcmpW(child.cFileName, L"..")) continue;
                lstrcpyW(path + base + 1, child.cFileName);
                if ((child.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                    !(child.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                    remove_partial(path, base + 1 + n);
                else if (child.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveDirectoryW(path);
                else DeleteFileW(path);
            } while (FindNextFileW(list, &child));
            FindClose(list);
        }
    }
    path[base] = 0;
    RemoveDirectoryW(path);
}

static Result extract(HANDLE archive, const WCHAR *folder, int parent)
{
    Directory dir;
    Result result = find_directory(archive, &dir);
    if (result != OK) return result;
    if (GetFileAttributesW(folder) != INVALID_FILE_ATTRIBUTES) return EXISTS;
    BYTE *buffer = malloc(2 * CHUNK);
    if (!buffer) return OUT_OF_MEMORY;

    WCHAR path[MAX_PATH];
    lstrcpynW(path, folder, parent + 1);
    int suffix = swprintf(path + parent, MAX_PATH - parent, L"~zip-%08lx-%08lx",
                          (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    if (suffix < 0 || !CreateDirectoryW(path, NULL)) { free(buffer); return WRITE_ERROR; }
    int base = parent + suffix, final_base = lstrlenW(folder);
    uint64_t pos = dir.start;
    for (uint64_t i = 0; i < dir.count && result == OK; ++i) {
        Entry entry;
        result = read_entry(archive, &pos, dir.end, &entry);
        if (result == OK) result = extract_entry(archive, dir.start, &entry, path, base, final_base, buffer);
    }
    path[base] = 0;
    if (result == OK && !MoveFileExW(path, folder, 0))
        result = GetLastError() == ERROR_ALREADY_EXISTS ? EXISTS : WRITE_ERROR;
    if (result != OK) remove_partial(path, base);
    free(buffer);
    return result;
}

int main(void)
{
    int argc;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    WCHAR archive[MAX_PATH], folder[MAX_PATH], *name = NULL;
    DWORD len = argv && argc == 2 ? GetFullPathNameW(argv[1], MAX_PATH, archive, &name) : 0;
    if (argv) LocalFree(argv);
    if (!len || len >= MAX_PATH || !name || lstrlenW(name) <= 4 ||
        lstrcmpiW(archive + len - 4, L".zip") || !component_ok(name, lstrlenW(name) - 4)) {
        MessageBoxW(NULL, L"Open a .zip file to extract it into a folder alongside the archive.",
                    L"Extract ZIP", MB_OK | MB_ICONWARNING);
        return BAD_PATH;
    }
    lstrcpynW(folder, archive, len - 3);
    HANDLE file = CreateFileW(archive, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    Result result = file == INVALID_HANDLE_VALUE ? READ_ERROR : extract(file, folder, (int)(name - archive));
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (result == OK) {
        OutputDebugStringA("zip: extracted archive successfully\n");
    } else {
        static const WCHAR *const errors[] = {
            NULL,
            L"The ZIP archive is damaged or incomplete.",
            L"This ZIP uses encryption, split volumes, special files, or a compression method that is unsupported.",
            L"The ZIP contains an invalid filename or a path that is too long.",
            L"A file or folder with the destination name already exists.",
            L"The ZIP archive could not be read.",
            L"The extracted files could not be written. Check the directory permissions and available space.",
            L"There is not enough memory to extract this ZIP.",
        };
        MessageBoxW(NULL, errors[result], L"Extract ZIP", MB_OK | MB_ICONERROR);
    }
    return result;
}
