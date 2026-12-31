/* apitest.exe — the standard DLLs: kernel32 extras, advapi32, bcrypt,
 * shlwapi, shell32, psapi, version, user32/gdi32 helpers, the ntdll and
 * memory calls .NET 8 makes */
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>
#include <winternl.h>

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d, error %lu)\n", what, __LINE__, GetLastError()); } } while (0)

/* imports by name, so this program also shows GetProcAddress across DLLs */
static FARPROC fn(const char *dll, const char *name)
{
    HMODULE m = LoadLibraryA(dll);
    return m ? GetProcAddress(m, name) : 0;
}

static void hex(const BYTE *b, int n, char *out) { for (int i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", b[i]); }

/* fibers: two switches back and forth, with data on each stack */
typedef VOID (WINAPI *fiber_fn)(LPVOID);
static VOID (WINAPI *g_switch)(LPVOID);
static LPVOID g_main_fiber;
static int g_fiber_steps;
static VOID WINAPI fiber_proc(LPVOID p)
{
    volatile double x = 1.5;
    g_fiber_steps += (int)(INT_PTR)p;
    g_switch(g_main_fiber);
    g_fiber_steps += x == 1.5 ? 10 : 1000;
    g_switch(g_main_fiber);
}

static volatile LONG g_flag;
static DWORD WINAPI waker(LPVOID p) { (void)p; Sleep(50); g_flag = 1; WakeByAddressAll((PVOID)&g_flag); return 0; }

int main(int argc, char **argv)
{
    char buf[512];
    WCHAR w[MAX_PATH];

    if (argc > 1 && !strcmp(argv[1], "child")) return 42;   /* for the CreateProcess test */

    /* ---- bcrypt: SHA-256 and HMAC ---- */
    NTSTATUS (WINAPI *hash)(void *, PUCHAR, ULONG, PUCHAR, ULONG, PUCHAR, ULONG) = (void *)fn("bcrypt.dll", "BCryptHash");
    BYTE d[32];
    CHECK("BCryptHash", hash && !hash((void *)0x41 /* BCRYPT_SHA256_ALG_HANDLE */, 0, 0, (PUCHAR)"abc", 3, d, 32));
    hex(d, 32, buf);
    CHECK("sha256(abc)", !strcmp(buf, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK("HMAC", hash && !hash((void *)0xB1, (PUCHAR)"key", 3, (PUCHAR)"The quick brown fox jumps over the lazy dog", 43, d, 32));
    hex(d, 32, buf);
    CHECK("hmac-sha256", !strcmp(buf, "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8"));

    /* ---- advapi32 ---- */
    HANDLE tok;
    CHECK("OpenProcessToken", OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok));
    BYTE tu[128];
    DWORD n;
    CHECK("GetTokenInformation", GetTokenInformation(tok, TokenUser, tu, sizeof(tu), &n));
    LPSTR sid;
    CHECK("ConvertSidToStringSid", ConvertSidToStringSidA(((TOKEN_USER *)tu)->User.Sid, &sid) && !strncmp(sid, "S-1-5-21-", 9));
    CloseHandle(tok);
    DWORD un = sizeof(buf);
    CHECK("GetUserName", GetUserNameA(buf, &un) && un > 1);
    BYTE r1[16] = { 0 }, r2[16] = { 0 };
    CHECK("RtlGenRandom", SystemFunction036(r1, 16) && SystemFunction036(r2, 16) && memcmp(r1, r2, 16));

    /* ---- shlwapi ---- */
    BOOL (WINAPI *combine)(LPSTR, LPCSTR, LPCSTR) = (void *)fn("shlwapi.dll", "PathCombineA");
    BOOL (WINAPI *relative)(LPCSTR) = (void *)fn("shlwapi.dll", "PathIsRelativeA");
    LPSTR (WINAPI *ext)(LPCSTR) = (void *)fn("shlwapi.dll", "PathFindExtensionA");
    int (WINAPI *logical)(LPCWSTR, LPCWSTR) = (void *)fn("shlwapi.dll", "StrCmpLogicalW");
    CHECK("PathCombine", combine && combine(buf, "C:\\a\\b", "..\\c.txt") && !strcmp(buf, "C:\\a\\c.txt"));
    CHECK("PathIsRelative", relative && relative("x\\y") && !relative("C:\\x"));
    CHECK("PathFindExtension", ext && !strcmp(ext("C:\\dir.v1\\file.tar.gz"), ".gz"));
    CHECK("StrCmpLogical", logical && logical(L"file2", L"file10") < 0);

    /* ---- shell32 ---- */
    HRESULT (WINAPI *known)(const GUID *, DWORD, HANDLE, LPWSTR *) = (void *)fn("shell32.dll", "SHGetKnownFolderPath");
    LPWSTR *(WINAPI *argvw)(LPCWSTR, int *) = (void *)fn("shell32.dll", "CommandLineToArgvW");
    static const GUID docs = { 0xFDD39AD0, 0x238F, 0x46AF, { 0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7 } };
    LPWSTR path = 0;
    CHECK("SHGetKnownFolderPath", known && !known(&docs, 0, 0, &path) && path && !wcscmp(path, L"C:\\Documents"));
    int ac = 0;
    LPWSTR *av = argvw ? argvw(L"prog \"a b\" c\\\"d", &ac) : 0;
    CHECK("CommandLineToArgvW", av && ac == 3 && !wcscmp(av[1], L"a b") && !wcscmp(av[2], L"c\"d"));
    /* SHGFI_EXETYPE, which PowerShell asks of each program it runs: 'PE'
     * for a console program, 'PE' and the subsystem version for a GUI one */
    DWORD_PTR (WINAPI *fileinfo)(LPCWSTR, DWORD, void *, UINT, UINT) = (void *)fn("shell32.dll", "SHGetFileInfoW");
    BYTE sfi[700];
    DWORD_PTR et = fileinfo ? fileinfo(L"C:\\Windows\\System32\\cmd.exe", 0, sfi, sizeof(sfi), 0x2000) : 0;
    CHECK("SHGFI_EXETYPE console", et == 0x4550);
    et = fileinfo ? fileinfo(L"C:\\Programs\\winhello.exe", 0, sfi, sizeof(sfi), 0x2000) : 0;
    CHECK("SHGFI_EXETYPE GUI", (et & 0xFFFF) == 0x4550 && (et >> 16));
    CHECK("SHGFI_EXETYPE not a program", fileinfo && !fileinfo(L"C:\\Windows\\System32\\kernel32.dll", 0, sfi, sizeof(sfi), 0x2000));

    /* ---- psapi and version ---- */
    BOOL (WINAPI *enum_mods)(HANDLE, HMODULE *, DWORD, LPDWORD) = (void *)fn("psapi.dll", "EnumProcessModules");
    HMODULE mods[64];
    CHECK("EnumProcessModules", enum_mods && enum_mods(GetCurrentProcess(), mods, sizeof(mods), &n) && n >= 4 * sizeof(HMODULE));
    CHECK("GetModuleFileName(DLL)", GetModuleFileNameA(GetModuleHandleA("kernel32.dll"), buf, sizeof(buf)) &&
                                    !strcmp(buf, sizeof(void *) == 8 ? "C:\\Windows\\System32\\kernel32.dll"
                                                                           : "C:\\Windows\\SysWOW64\\kernel32.dll"));
    DWORD (WINAPI *vsize)(LPCSTR, LPDWORD) = (void *)fn("version.dll", "GetFileVersionInfoSizeA");
    CHECK("version resource", vsize && vsize("C:\\Windows\\System32\\kernel32.dll", &n));   /* as on Windows */
    CHECK("no version resource", vsize && !vsize("C:\\Windows\\System32\\psapi.dll", &n));

    /* ---- gdi32: GetDIBits gives as many pixels as the caller's DIB is wide
     * (Lazarus's LCL reads one pixel into a DWORD to learn a bitmap's row order) ---- */
    {
        HDC sdc = GetDC(0), mdc = CreateCompatibleDC(sdc);
        HBITMAP bmp = CreateCompatibleBitmap(sdc, 16, 8);
        HGDIOBJ old = SelectObject(mdc, bmp);
        SetPixel(mdc, 0, 7, RGB(255, 0, 0));
        SetPixel(mdc, 1, 7, RGB(0, 255, 0));
        SelectObject(mdc, old);
        struct { BITMAPINFOHEADER h; DWORD colors[256]; } bi;
        memset(&bi, 0, sizeof bi);
        bi.h.biSize = sizeof bi.h;
        CHECK("GetDIBits describes the bitmap", GetDIBits(sdc, bmp, 0, 1, NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS) &&
                                                bi.h.biWidth == 16 && bi.h.biHeight == 8);
        bi.h.biWidth = 1;
        bi.h.biBitCount = 32;
        bi.h.biCompression = BI_RGB;
        struct { DWORD px, guard[3]; } one = { 0, { 0x5A5A5A5A, 0x5A5A5A5A, 0x5A5A5A5A } };
        CHECK("GetDIBits of a one-pixel-wide DIB", GetDIBits(sdc, bmp, 0, 1, &one.px, (BITMAPINFO *)&bi, DIB_RGB_COLORS) == 1 &&
                                                   (one.px & 0xFFFFFF) == 0xFF0000 && one.guard[0] == 0x5A5A5A5A &&
                                                   one.guard[2] == 0x5A5A5A5A);
        DeleteObject(bmp);
        DeleteDC(mdc);
        ReleaseDC(0, sdc);
    }

    /* ---- gdi32: a 32-bit CreateBitmap keeps its alpha, as on a 32-bit
     * screen, and stays a device-dependent bitmap (Lazarus's LCL makes its
     * icons so; they showed black where they were transparent) ---- */
    {
        DWORD px[4] = { 0x80800000, 0x00000000, 0xFF00FF00, 0x40000040 };   /* (premultiplied) */
        HBITMAP bmp = CreateBitmap(2, 2, 1, 32, px);
        BITMAP b;
        DIBSECTION ds;
        memset(&b, 0, sizeof b);
        CHECK("CreateBitmap 32-bit", bmp && GetObjectW(bmp, sizeof b, &b) == sizeof b && b.bmBitsPixel == 32 &&
                                     b.bmWidth == 2 && b.bmHeight == 2 && !b.bmBits);
        CHECK("a 32-bit CreateBitmap is no DIB section", GetObjectW(bmp, sizeof ds, &ds) == sizeof(BITMAP));
        struct { BITMAPINFOHEADER h; DWORD colors[3]; } bi;
        memset(&bi, 0, sizeof bi);
        bi.h.biSize = sizeof bi.h; bi.h.biWidth = 2; bi.h.biHeight = -2; bi.h.biPlanes = 1; bi.h.biBitCount = 32; bi.h.biCompression = BI_RGB;
        DWORD got[4] = { 0 };
        HDC sdc = GetDC(0);
        CHECK("GetDIBits keeps CreateBitmap's alpha", GetDIBits(sdc, bmp, 0, 2, got, (BITMAPINFO *)&bi, DIB_RGB_COLORS) == 2 &&
                                                     got[0] == px[0] && got[1] == px[1] && got[2] == px[2] && got[3] == px[3]);
        if (got[0] != px[0] || got[3] != px[3]) printf("apitest: GetDIBits gave %08lx %08lx %08lx %08lx\n", got[0], got[1], got[2], got[3]);
        HBITMAP dib = CreateDIBitmap(sdc, &bi.h, CBM_INIT, px, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        memset(got, 0, sizeof got);
        CHECK("CreateDIBitmap keeps the alpha", dib && GetDIBits(sdc, dib, 0, 2, got, (BITMAPINFO *)&bi, DIB_RGB_COLORS) == 2 &&
                                                got[0] == px[0] && got[3] == px[3]);
        /* drawn with its alpha: the transparent pixel leaves white as it was */
        void *wbits;
        bi.h.biWidth = 2; bi.h.biHeight = -2;
        HBITMAP white = CreateDIBSection(sdc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &wbits, NULL, 0);
        if (white) memset(wbits, 0xFF, 16);
        HDC sd = CreateCompatibleDC(sdc), dd = CreateCompatibleDC(sdc);
        HGDIOBJ o1 = SelectObject(sd, bmp), o2 = SelectObject(dd, white);
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        BOOL ok = white && AlphaBlend(dd, 0, 0, 2, 2, sd, 0, 0, 2, 2, bf);
        DWORD *w = wbits;
        CHECK("AlphaBlend with CreateBitmap's alpha", ok && (w[1] & 0xFFFFFF) == 0xFFFFFF && (w[2] & 0xFFFFFF) == 0x00FF00 &&
                                                       (w[0] & 0xFFFFFF) == 0xFF7F7F);
        if (ok) printf("apitest: blended %08lx %08lx %08lx %08lx\n", w[0], w[1], w[2], w[3]);
        SelectObject(sd, o1); SelectObject(dd, o2);
        DeleteDC(sd); DeleteDC(dd);
        DeleteObject(white); DeleteObject(dib); DeleteObject(bmp);
        ReleaseDC(0, sdc);
    }

    /* ---- kernel32: file mapping, rename, attributes ---- */
    HANDLE f = CreateFileA("C:\\Temp\\map.bin", GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (f == INVALID_HANDLE_VALUE) { CreateDirectoryA("C:\\Temp", 0); f = CreateFileA("C:\\Temp\\map.bin", GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0); }
    DWORD wr;
    WriteFile(f, "hello mapping", 13, &wr, 0);
    HANDLE map = CreateFileMappingA(f, 0, PAGE_READWRITE, 0, 0, 0);
    char *v = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0) : 0;
    CHECK("MapViewOfFile", v && !memcmp(v, "hello mapping", 13));
    if (v) { v[0] = 'J'; UnmapViewOfFile(v); }
    CloseHandle(map);
    SetFilePointer(f, 0, 0, FILE_BEGIN);
    char rb[16] = { 0 };
    ReadFile(f, rb, 13, &wr, 0);
    CHECK("mapping written back", !memcmp(rb, "Jello mapping", 13));
    CloseHandle(f);
    DeleteFileA("C:\\Temp\\map2.bin");
    CHECK("MoveFileEx", MoveFileExA("C:\\Temp\\map.bin", "C:\\Temp\\map2.bin", 0) &&
                        GetFileAttributesA("C:\\Temp\\map.bin") == INVALID_FILE_ATTRIBUTES &&
                        GetFileAttributesA("C:\\Temp\\map2.bin") != INVALID_FILE_ATTRIBUTES);
    WIN32_FILE_ATTRIBUTE_DATA fad;
    CHECK("GetFileAttributesEx", GetFileAttributesExA("C:\\Temp\\map2.bin", GetFileExInfoStandard, &fad) && fad.nFileSizeLow == 13);
    DeleteFileA("C:\\Temp\\map2.bin");

#ifdef _WIN64
    /* ---- placeholders (VirtualAlloc2, MapViewOfFile3): how coreclr maps a
     * single-file .NET program's assemblies, a view per section at page
     * (not 64 KiB) offsets, write-copy views private ---- */
    {
        PVOID (WINAPI *alloc2)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, PVOID, ULONG) = (void *)fn("kernelbase.dll", "VirtualAlloc2");
        PVOID (WINAPI *map3)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, PVOID, ULONG) =
            (void *)fn("kernelbase.dll", "MapViewOfFile3");
        HANDLE pf = CreateFileA("C:\\Temp\\ph.bin", GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
        static char page[4096];
        DWORD w2;
        for (int i = 0; i < 3; i++) { memset(page, 'a' + i, sizeof(page)); WriteFile(pf, page, sizeof(page), &w2, 0); }
        HANDLE sec = CreateFileMappingA(pf, 0, PAGE_READONLY, 0, 0, 0);
        char *ph = alloc2 && sec ? alloc2(GetCurrentProcess(), 0, 3 * 4096, MEM_RESERVE | 0x40000 /* MEM_RESERVE_PLACEHOLDER */,
                                         PAGE_NOACCESS, 0, 0) : 0;
        CHECK("VirtualAlloc2 placeholder", ph != 0);
        BOOL split = ph && VirtualFree(ph, 4096, MEM_RELEASE | 0x2 /* MEM_PRESERVE_PLACEHOLDER */) &&
                     VirtualFree(ph + 4096, 4096, MEM_RELEASE | 0x2);
        CHECK("split placeholder", split);
        char *v1 = split ? map3(sec, GetCurrentProcess(), ph, 2 * 4096, 4096, 0x4000 /* MEM_REPLACE_PLACEHOLDER */,
                                PAGE_READONLY, 0, 0) : 0;
        char *v2 = split ? map3(sec, GetCurrentProcess(), ph + 4096, 4096, 4096, 0x4000, 0x08 /* PAGE_WRITECOPY */, 0, 0) : 0;
        CHECK("MapViewOfFile3 into placeholder", v1 == ph && v2 == ph + 4096 && v1[0] == 'c' && v2[4095] == 'b');
        if (v2) v2[0] = 'X';
        char *c3 = split ? alloc2(GetCurrentProcess(), ph + 8192, 4096, MEM_RESERVE | MEM_COMMIT | 0x4000, PAGE_READWRITE, 0, 0) : 0;
        CHECK("commit into placeholder", c3 == ph + 8192 && (c3[0] = 7) == 7);
        if (v1) UnmapViewOfFile(v1);
        if (v2) UnmapViewOfFile(v2);
        if (c3) VirtualFree(c3, 0, MEM_RELEASE);
        CloseHandle(sec);
        SetFilePointer(pf, 4096, 0, FILE_BEGIN);
        char rb2 = 0;
        ReadFile(pf, &rb2, 1, &w2, 0);
        CHECK("write-copy view kept off the file", v2 && rb2 == 'b');
        CloseHandle(pf);
        DeleteFileA("C:\\Temp\\ph.bin");
    }
#endif
    /* ---- ntdll: interlocked lists shared with kernel32, bit maps ---- */
    {
        static SLIST_HEADER head;
        static SLIST_ENTRY e1, e2;
        InitializeSListHead(&head);
        PSLIST_ENTRY (WINAPI *rtl_push)(PSLIST_HEADER, PSLIST_ENTRY) = (void *)fn("ntdll.dll", "RtlInterlockedPushEntrySList");
        PSLIST_ENTRY (WINAPI *rtl_flush)(PSLIST_HEADER) = (void *)fn("ntdll.dll", "RtlInterlockedFlushSList");
        InterlockedPushEntrySList(&head, &e1);
        if (rtl_push) rtl_push(&head, &e2);
        CHECK("SList kernel32 + ntdll", rtl_push && rtl_flush && QueryDepthSList(&head) == 2 && rtl_flush(&head) == &e2 &&
                                        e2.Next == &e1 && QueryDepthSList(&head) == 0);
        struct { ULONG size; ULONG *buf; } bm;
        ULONG bits[2] = { 0 };
        VOID (WINAPI *init_bm)(void *, ULONG *, ULONG) = (void *)fn("ntdll.dll", "RtlInitializeBitMap");
        ULONG (WINAPI *find_set)(void *, ULONG, ULONG) = (void *)fn("ntdll.dll", "RtlFindClearBitsAndSet");
        VOID (WINAPI *clear_bits)(void *, ULONG, ULONG) = (void *)fn("ntdll.dll", "RtlClearBits");
        if (init_bm) init_bm(&bm, bits, 40);
        CHECK("RtlFindClearBitsAndSet", init_bm && find_set && clear_bits && find_set(&bm, 30, 0) == 0 &&
                                        find_set(&bm, 8, 0) == 30 && find_set(&bm, 4, 0) == 0xFFFFFFFF &&
                                        (clear_bits(&bm, 10, 5), find_set(&bm, 5, 0)) == 10 && bits[0] == 0xFFFFFFFF);
    }
    /* ---- code pages: bad arguments are errors, not faults (.NET 8's JIT) ---- */
    SetLastError(0);
    CHECK("WideCharToMultiByte(NULL)", !WideCharToMultiByte(CP_UTF8, 0, 0, -1, 0, 0, 0, 0) && GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK("MultiByteToWideChar(NULL)", !MultiByteToWideChar(CP_UTF8, 0, 0, -1, 0, 0) && GetLastError() == ERROR_INVALID_PARAMETER);
    /* ---- the UCRT's float helpers (.NET 8's clrjit), urlmon's MIME sniffing (WPF) ---- */
    {
        float (__cdecl *copysignf_)(float, float) = (void *)fn("ucrtbase.dll", "_copysignf");
        int (__cdecl *isnanf_)(float) = (void *)fn("ucrtbase.dll", "_isnanf");
        volatile float zero = 0.0f;
        CHECK("_copysignf/_isnanf", copysignf_ && isnanf_ && copysignf_(2.0f, -1.0f) == -2.0f && isnanf_(zero / zero) && !isnanf_(1.0f));
        HRESULT (WINAPI *mime)(void *, LPCWSTR, void *, DWORD, LPCWSTR, DWORD, LPWSTR *, DWORD) = (void *)fn("urlmon.dll", "FindMimeFromData");
        void (WINAPI *task_free)(void *) = (void *)fn("ole32.dll", "CoTaskMemFree");
        LPWSTR m1 = 0, m2 = 0;
        CHECK("FindMimeFromData", mime && task_free && !mime(0, L"pack://application:,,,/Icons/logo.PNG", 0, 0, 0, 0, &m1, 0) &&
                                  !wcscmp(m1, L"image/png") &&
                                  !mime(0, 0, (void *)"GIF89a....", 10, 0, 0, &m2, 0) && !wcscmp(m2, L"image/gif"));
        if (task_free) { task_free(m1); task_free(m2); }
    }

    /* ---- completion ports, WaitOnAddress, timers ---- */
    HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, 0, 0, 1);
    PostQueuedCompletionStatus(port, 7, 99, 0);
    ULONG_PTR key = 0;
    LPOVERLAPPED ov;
    CHECK("IOCP", GetQueuedCompletionStatus(port, &n, &key, &ov, 1000) && n == 7 && key == 99);
    CHECK("IOCP timeout", !GetQueuedCompletionStatus(port, &n, &key, &ov, 10) && GetLastError() == WAIT_TIMEOUT);
    CloseHandle(port);
    LONG zero = 0;
    HANDLE t = CreateThread(0, 0, waker, 0, 0, 0);
    CHECK("WaitOnAddress", WaitOnAddress(&g_flag, &zero, sizeof(zero), 2000) && g_flag == 1);
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    HANDLE timer = CreateWaitableTimerW(0, TRUE, 0);
    LARGE_INTEGER due;
    due.QuadPart = -300000;                                 /* 30 ms */
    ULONGLONG t0 = GetTickCount64();
    CHECK("waitable timer", SetWaitableTimer(timer, &due, 0, 0, 0, FALSE) && WaitForSingleObject(timer, 2000) == WAIT_OBJECT_0 &&
                            GetTickCount64() - t0 >= 20);
    CloseHandle(timer);

    /* ---- processes ---- */
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    char cmd[] = "apitest.exe child";
    DWORD code = 0;
    CHECK("CreateProcess", CreateProcessA(0, cmd, 0, 0, FALSE, 0, 0, 0, &si, &pi) &&
                           WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0 &&
                           GetExitCodeProcess(pi.hProcess, &code) && code == 42);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    /* ---- messages and NLS ---- */
    CHECK("FormatMessage", FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, 0, 2, 0, buf, sizeof(buf), 0) &&
                           !strncmp(buf, "The system cannot find the file specified.", 42));
    DWORD_PTR args[] = { (DWORD_PTR)"world", 7 };
    CHECK("FormatMessage inserts", FormatMessageA(FORMAT_MESSAGE_FROM_STRING | FORMAT_MESSAGE_ARGUMENT_ARRAY, "hello %1 %2!d!", 0, 0,
                                                  buf, sizeof(buf), (va_list *)args) && !strcmp(buf, "hello world 7"));
    CHECK("CompareStringOrdinal", CompareStringOrdinal(L"Abc", -1, L"aBC", -1, TRUE) == CSTR_EQUAL);
    CHECK("LCMapString", LCMapStringW(0x409, LCMAP_UPPERCASE, L"straße", -1, w, MAX_PATH) && w[0] == 'S' && w[4] == 0xDF);

    /* ---- user32/gdi32 without a window ---- */
    RECT a = { 0, 0, 10, 10 }, b = { 5, 5, 20, 20 }, c;
    CHECK("IntersectRect", IntersectRect(&c, &a, &b) && c.left == 5 && c.right == 10);
    sprintf(buf, "%d", 0);
    wsprintfA(buf, "%s-%d", "x", 5);
    CHECK("wsprintf", !strcmp(buf, "x-5"));
    HDC mem = CreateCompatibleDC(0);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = 8; bi.bmiHeader.biHeight = -8; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    DWORD *px = 0;
    HBITMAP dib = CreateDIBSection(mem, &bi, 0, (void **)&px, 0, 0);
    SelectObject(mem, dib);
    SetPixel(mem, 2, 3, RGB(255, 0, 0));
    CHECK("DIB section BGRA", px && (px[3 * 8 + 2] & 0xFFFFFF) == 0xFF0000 && GetPixel(mem, 2, 3) == RGB(255, 0, 0));
    DeleteDC(mem);
    DeleteObject(dib);

    /* ---- registry ---- */
    HKEY rk, rk2;
    DWORD disp = 0, type = 0, dv = 0;
    n = sizeof(buf);
    CHECK("default key", !RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "ProductName",
                                       RRF_RT_REG_SZ, &type, buf, &n) && type == REG_SZ && n > 1);
    RegDeleteTreeA(HKEY_CURRENT_USER, "Software\\NovaTest");
    CHECK("RegCreateKeyEx", !RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\NovaTest\\Sub", 0, 0, 0, KEY_ALL_ACCESS, 0, &rk, &disp) &&
                            disp == REG_CREATED_NEW_KEY);
    dv = 0x12345678;
    CHECK("RegSetValueEx", !RegSetValueExA(rk, "Num", 0, REG_DWORD, (BYTE *)&dv, 4) &&
                           !RegSetValueExW(rk, L"Str", 0, REG_SZ, (const BYTE *)L"héllo", 12));
    dv = 0; n = 4;
    CHECK("RegQueryValueEx", !RegQueryValueExA(rk, "num", 0, &type, (BYTE *)&dv, &n) && type == REG_DWORD && dv == 0x12345678);
    n = sizeof(buf);
    CHECK("RegQueryValueExA utf-8", !RegQueryValueExA(rk, "Str", 0, &type, (BYTE *)buf, &n) && !strcmp(buf, "h\xc3\xa9llo"));
    n = 2;
    CHECK("ERROR_MORE_DATA", RegQueryValueExW(rk, L"Str", 0, 0, (BYTE *)w, &n) == ERROR_MORE_DATA && n == 12);
    RegCloseKey(rk);
    CHECK("RegOpenKeyEx", !RegOpenKeyExA(HKEY_CURRENT_USER, "SOFTWARE\\novatest", 0, KEY_READ, &rk2));
    n = sizeof(buf);
    CHECK("RegEnumKeyEx", !RegEnumKeyExA(rk2, 0, buf, &n, 0, 0, 0, 0) && !strcmp(buf, "Sub") &&
                          RegEnumKeyExA(rk2, 1, buf, &n, 0, 0, 0, 0) == ERROR_NO_MORE_ITEMS);
    DWORD nsub = 0, nval = 9;
    CHECK("RegQueryInfoKey", !RegQueryInfoKeyA(rk2, 0, 0, 0, &nsub, 0, 0, &nval, 0, 0, 0, 0) && nsub == 1 && nval == 0);
    RegCloseKey(rk2);
    typedef DWORD (WINAPI *shget_t)(HKEY, LPCSTR, LPCSTR, LPDWORD, LPVOID, LPDWORD);
    shget_t shget = (shget_t)fn("shlwapi.dll", "SHGetValueA");
    dv = 0; n = 4;
    CHECK("SHGetValue", shget && !shget(HKEY_CURRENT_USER, "Software\\NovaTest\\Sub", "Num", &type, &dv, &n) && dv == 0x12345678);
    typedef LSTATUS (WINAPI *regopen_t)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
    regopen_t adv_open = (regopen_t)fn("advapi32.dll", "RegOpenKeyExA");
    CHECK("advapi32 forwarder", adv_open && !adv_open(HKEY_CURRENT_USER, "Software\\NovaTest\\Sub", 0, KEY_READ, &rk) && !RegCloseKey(rk));
    CHECK("RegDeleteTree", !RegDeleteTreeA(HKEY_CURRENT_USER, "Software\\NovaTest") &&
                           RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\NovaTest", 0, KEY_READ, &rk) == ERROR_FILE_NOT_FOUND);
    CHECK("RegOpenKeyEx below a missing key: ERROR_FILE_NOT_FOUND, as on Windows",
          RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\NovaTest\\Sub\\Deeper", 0, KEY_READ, &rk) == ERROR_FILE_NOT_FOUND);

    /* ---- firmware tables (SMBIOS, ACPI) ---- */
    UINT (WINAPI *fwget)(DWORD, DWORD, PVOID, DWORD) = (void *)fn("kernel32.dll", "GetSystemFirmwareTable");
    UINT (WINAPI *fwenum)(DWORD, PVOID, DWORD) = (void *)fn("kernel32.dll", "EnumSystemFirmwareTables");
    CHECK("GetSystemFirmwareTable, EnumSystemFirmwareTables", fwget && fwenum);
    if (fwget && fwenum) {
        UINT need = fwget(0x52534D42 /* 'RSMB' */, 0, NULL, 0);
        BYTE *sm = need ? HeapAlloc(GetProcessHeap(), 0, need) : NULL;
        /* RawSMBIOSData: version, then Length bytes of structures, the first a type 0 (BIOS) or 1 (system) */
        CHECK("GetSystemFirmwareTable('RSMB'): the SMBIOS tables", sm && fwget(0x52534D42 /* 'RSMB' */, 0, sm, need) == need &&
              sm[1] >= 2 && *(DWORD *)(sm + 4) + 8 == need && sm[8] <= 1);
        if (sm) HeapFree(GetProcessHeap(), 0, sm);
        DWORD ids[64];
        UINT n = fwenum(0x41435049 /* 'ACPI' */, ids, sizeof(ids));
        BOOL facp = FALSE;
        for (UINT i = 0; i < n / 4 && i < 64; i++) facp |= !memcmp(&ids[i], "FACP", 4);
        CHECK("EnumSystemFirmwareTables('ACPI') lists the FADT", n >= 8 && facp);
        BYTE fadt[512];
        need = fwget(0x41435049, 0x50434146 /* 'PCAF': "FACP" in memory */, fadt, sizeof(fadt));
        CHECK("GetSystemFirmwareTable('ACPI', 'PCAF'): the FADT", need >= 36 && need <= sizeof(fadt) && !memcmp(fadt, "FACP", 4));
    }
    CHECK("ntdll exports each Nt function as Zw too", fn("ntdll.dll", "ZwClose") && fn("ntdll.dll", "ZwClose") == fn("ntdll.dll", "NtClose"));

    /* ---- fibers ---- */
    LPVOID (WINAPI *conv)(LPVOID) = (void *)fn("kernel32.dll", "ConvertThreadToFiber");
    LPVOID (WINAPI *mk)(SIZE_T, fiber_fn, LPVOID) = (void *)fn("kernel32.dll", "CreateFiber");
    BOOL (WINAPI *isf)(void) = (void *)fn("kernel32.dll", "IsThreadAFiber");
    VOID (WINAPI *del)(LPVOID) = (void *)fn("kernel32.dll", "DeleteFiber");
    g_switch = (void *)fn("kernel32.dll", "SwitchToFiber");
    CHECK("fiber APIs", conv && mk && isf && del && g_switch && !isf());
    if (conv && mk && isf && del && g_switch) {
        g_main_fiber = conv((LPVOID)7);
        LPVOID f = mk(64 * 1024, fiber_proc, (LPVOID)3);
        volatile int local = 99;
        g_switch(f);
        CHECK("SwitchToFiber", g_fiber_steps == 3 && local == 99 && isf());
        g_switch(f);
        CHECK("fiber resumes", g_fiber_steps == 13 && local == 99);
        CHECK("GetFiberData", *(LPVOID *)g_main_fiber == (LPVOID)7);
        del(f);
    }

    /* ---- normaliz: IDN (Punycode); usp10: itemizing; ncrypt: the provider opens ---- */
    {
        int (WINAPI *to_ascii)(DWORD, LPCWSTR, int, LPWSTR, int) = (void *)fn("normaliz.dll", "IdnToAscii");
        int (WINAPI *to_uni)(DWORD, LPCWSTR, int, LPWSTR, int) = (void *)fn("normaliz.dll", "IdnToUnicode");
        WCHAR idn[64], back[64];
        int k = to_ascii ? to_ascii(0, L"b\u00fccher.de", -1, idn, 64) : 0;
        CHECK("IdnToAscii", k && !wcscmp(idn, L"xn--bcher-kva.de"));
        CHECK("IdnToUnicode", to_uni && to_uni(0, idn, -1, back, 64) && !wcscmp(back, L"b\u00fccher.de"));
        HRESULT (WINAPI *itemize)(const WCHAR *, int, int, const void *, const void *, void *, int *) =
            (void *)fn("usp10.dll", "ScriptItemize");
        int items[2 * 8], nitems = 0;
        CHECK("ScriptItemize", itemize && !itemize(L"Hello, world", 12, 7, 0, 0, items, &nitems) && nitems >= 1 &&
                               items[0] == 0 && items[2 * nitems] == 12);
        LONG (WINAPI *open_prov)(ULONG_PTR *, LPCWSTR, DWORD) = (void *)fn("ncrypt.dll", "NCryptOpenStorageProvider");
        LONG (WINAPI *free_obj)(ULONG_PTR) = (void *)fn("ncrypt.dll", "NCryptFreeObject");
        ULONG_PTR prov = 0;
        CHECK("NCryptOpenStorageProvider", open_prov && !open_prov(&prov, 0, 0) && prov && free_obj && !free_obj(prov));
    }

    /* ---- user32: every system parameter WPF's SystemParameters reads (a FALSE throws in the program) ---- */
    {
        BOOL (WINAPI *spi)(UINT, UINT, PVOID, UINT) = (void *)fn("user32.dll", "SystemParametersInfoW");
        static const UINT gets[] = { 0x0005, 0x000A, 0x0016, 0x0019, 0x001B, 0x0026, 0x0044, 0x005F, 0x0062, 0x0064,
                                     0x0066, 0x0068, 0x006A, 0x1002, 0x1004, 0x1006, 0x1008, 0x100A, 0x100E, 0x1010,
                                     0x1012, 0x1014, 0x1016, 0x1018, 0x101A, 0x1020, 0x1022, 0x1024, 0x103E, 0x1042,
                                     0x2004, 0x2006, 0x200E, 0x2010 };
        int bad = 0;
        for (unsigned i = 0; i < sizeof(gets) / sizeof(gets[0]); i++) {
            DWORD v[4] = { 0 };
            if (!spi || !spi(gets[i], 0, v, 0)) { printf("SystemParametersInfo(0x%04x) failed\n", gets[i]); bad = 1; }
        }
        CHECK("SystemParametersInfo: WPF's parameters", !bad);
        int sp = 0;
        CHECK("SPI_ICONHORIZONTALSPACING", spi && spi(0x000D, 0, &sp, 0) && sp > 0);
        struct { UINT cbSize; DWORD dwFlags; LPWSTR lpszDefaultScheme; } hc = { sizeof(hc), 0xFFFFFFFF, 0 };
        CHECK("SPI_GETHIGHCONTRAST", spi && spi(0x0042, sizeof(hc), &hc, 0) && !(hc.dwFlags & 1 /* HCF_HIGHCONTRASTON */) &&
                                     hc.lpszDefaultScheme);
    }

    /* a heap made to hold code (HEAP_CREATE_ENABLE_EXECUTE: Mono's code
     * manager) gives memory that runs; the process heap's does not need to */
    {
        HANDLE xh = HeapCreate(0x00040000 /* HEAP_CREATE_ENABLE_EXECUTE */, 0, 0);
        CHECK("HeapCreate(HEAP_CREATE_ENABLE_EXECUTE)", xh != NULL);
        BYTE *code = xh ? HeapAlloc(xh, 0, 64) : NULL;
        CHECK("HeapAlloc on it", code != NULL);
        if (code) {
            static const BYTE ret42[] = { 0xB8, 42, 0, 0, 0, 0xC3 };     /* mov eax, 42; ret */
            memcpy(code, ret42, sizeof ret42);
            MEMORY_BASIC_INFORMATION mbi;
            CHECK("its memory may run code", VirtualQuery(code, &mbi, sizeof mbi) &&
                  (mbi.Protect & (PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE)));
            CHECK("code in it runs", ((int (*)(void))code)() == 42);
            BYTE *big = HeapAlloc(xh, 0, 512 * 1024);
            CHECK("a large block of it may run code too", big && VirtualQuery(big, &mbi, sizeof mbi) &&
                  (mbi.Protect & (PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE)));
            if (big) HeapFree(xh, 0, big);
            CHECK("HeapFree on it", HeapFree(xh, 0, code));
        }
    }
    /* the system's window classes, asked for with no instance (Windows
     * Forms superclasses BUTTON and STATIC this way) */
    {
        typedef BOOL (WINAPI *GciFn)(HINSTANCE, LPCWSTR, WNDCLASSW *);
        GciFn gci = (GciFn)GetProcAddress(LoadLibraryW(L"user32.dll"), "GetClassInfoW");
        WNDCLASSW wc;
        memset(&wc, 0, sizeof wc);
        BOOL got = gci ? gci(NULL, L"BUTTON", &wc) : 0;
        CHECK("GetClassInfoW(NULL, BUTTON)", got && wc.lpfnWndProc);
        CHECK("its result reads as true in one byte too", (got & 0xFF) != 0);
        memset(&wc, 0, sizeof wc);
        CHECK("GetClassInfoW(NULL, STATIC)", gci && gci(NULL, L"STATIC", &wc) && wc.lpfnWndProc);
    }
    /* kernel32's own VerLanguageNameW (Mono's Windows Forms calls it) */
    {
        typedef DWORD (WINAPI *VlnFn)(DWORD, LPWSTR, DWORD);
        VlnFn vln = (VlnFn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "VerLanguageNameW");
        WCHAR ln[64] = { 0 };
        CHECK("kernel32 VerLanguageNameW", vln && vln(0x409, ln, 64) == 23 && !lstrcmpW(ln, L"English (United States)"));
    }
    printf("apitest: %d passed, %d failed\n", pass, fail);
    return fail != 0;
}
