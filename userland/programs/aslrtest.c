/* aslrtest.exe — where programs and DLLs are loaded (ASLR).
 *
 * An image marked DYNAMIC_BASE gets a base of its own each boot, kept for
 * the rest of it and the same in every process, as on Windows; the header
 * in memory then gives the base it was loaded at.  This checks the
 * program itself and kernel32 against their files, and that a second
 * process finds both at the same addresses, while its memory and first
 * stack start elsewhere.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define DLLCH_HIGH_ENTROPY_VA 0x0020
#define DLLCH_DYNAMIC_BASE    0x0040

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

/* The base and DllCharacteristics @m's file asks for */
static int file_header(HMODULE m, ULONGLONG *pref, WORD *dllch)
{
    WCHAR path[MAX_PATH];
    if (!GetModuleFileNameW(m, path, MAX_PATH)) return 0;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    static BYTE buf[4096];
    DWORD got = 0;
    BOOL ok = ReadFile(f, buf, sizeof(buf), &got, NULL);
    CloseHandle(f);
    if (!ok || got < sizeof(IMAGE_DOS_HEADER)) return 0;
    LONG nt = ((IMAGE_DOS_HEADER *)buf)->e_lfanew;
    if (nt < 0 || (DWORD)nt + sizeof(IMAGE_NT_HEADERS) > got) return 0;
    IMAGE_NT_HEADERS *h = (IMAGE_NT_HEADERS *)(buf + nt);
    *pref = h->OptionalHeader.ImageBase;
    *dllch = h->OptionalHeader.DllCharacteristics;
    return 1;
}

static ULONGLONG loaded_header_base(HMODULE m)
{
    IMAGE_NT_HEADERS *h = (IMAGE_NT_HEADERS *)((BYTE *)m + ((IMAGE_DOS_HEADER *)m)->e_lfanew);
    return h->OptionalHeader.ImageBase;
}

static void check_module(const char *name, HMODULE m)
{
    ULONGLONG pref = 0;
    WORD dllch = 0;
    char what[128];
    snprintf(what, sizeof(what), "%s: its file's header read", name);
    CHECK(what, file_header(m, &pref, &dllch));
    snprintf(what, sizeof(what), "%s: DYNAMIC_BASE", name);
    CHECK(what, dllch & DLLCH_DYNAMIC_BASE);
    snprintf(what, sizeof(what), "%s: not at the base its file asks for", name);
    CHECK(what, (ULONGLONG)(ULONG_PTR)m != pref);
    snprintf(what, sizeof(what), "%s: 64 KiB aligned", name);
    CHECK(what, ((ULONG_PTR)m & 0xFFFF) == 0);
    snprintf(what, sizeof(what), "%s: its header in memory gives where it is", name);
    CHECK(what, loaded_header_base(m) == (ULONGLONG)(ULONG_PTR)m);
#ifdef _WIN64
    if (dllch & DLLCH_HIGH_ENTROPY_VA) {
        snprintf(what, sizeof(what), "%s: above 4 GiB (HIGH_ENTROPY_VA)", name);
        CHECK(what, (ULONG_PTR)m > 0xFFFFFFFFull);
    }
#endif
}

int main(int argc, char **argv)
{
    HMODULE exe = GetModuleHandleW(NULL), k32 = GetModuleHandleW(L"kernel32.dll");

    /* The second process: are they where the first one found them? */
    volatile char here = 0;                                  /* where main's frame is on the first stack */
    void *mem = VirtualAlloc(NULL, 0x10000, MEM_RESERVE, PAGE_NOACCESS);
    if (argc == 6 && !strcmp(argv[1], "child")) {
        ULONGLONG want_exe = _strtoui64(argv[2], NULL, 16), want_k32 = _strtoui64(argv[3], NULL, 16);
        ULONGLONG their_mem = _strtoui64(argv[4], NULL, 16), their_stack = _strtoui64(argv[5], NULL, 16);
        return ((ULONGLONG)(ULONG_PTR)exe == want_exe ? 0 : 1) | ((ULONGLONG)(ULONG_PTR)k32 == want_k32 ? 0 : 2) |
               ((ULONGLONG)(ULONG_PTR)mem == their_mem ? 4 : 0) | ((ULONGLONG)(ULONG_PTR)&here == their_stack ? 8 : 0);
    }

    check_module("aslrtest.exe", exe);
    check_module("kernel32.dll", k32);
    check_module("ntdll.dll", GetModuleHandleW(L"ntdll.dll"));
    CHECK("a relocated program runs its relocated code", GetProcAddress(k32, "GetTickCount") == (FARPROC)GetTickCount);

    char self[MAX_PATH], cmd[MAX_PATH + 64];
    GetModuleFileNameA(NULL, self, MAX_PATH);
    snprintf(cmd, sizeof(cmd), "\"%s\" child %llx %llx %llx %llx", self,
             (ULONGLONG)(ULONG_PTR)exe, (ULONGLONG)(ULONG_PTR)k32,
             (ULONGLONG)(ULONG_PTR)mem, (ULONGLONG)(ULONG_PTR)&here);
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    DWORD code = 0xFFFFFFFF;
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 30000);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CHECK("a second process finds the program at the same base", code != 0xFFFFFFFF && !(code & 1));
    CHECK("a second process finds kernel32 at the same base", code != 0xFFFFFFFF && !(code & 2));
#ifdef _WIN64
    /* A HIGH_ENTROPY_VA program's memory and first stack start at random
     * places in each process (1 in 2^24 and 2^16 of matching by chance;
     * 32-bit programs get 256 places, too few to test this way) */
    CHECK("a second process's memory starts elsewhere", code != 0xFFFFFFFF && !(code & 4));
    CHECK("a second process's first stack starts elsewhere", code != 0xFFFFFFFF && !(code & 8));
#endif

    printf("aslrtest: %d passed, %d failed\n", pass, fail);
    return fail != 0;
}
