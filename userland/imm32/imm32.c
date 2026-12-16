/*
 * imm32.dll — input method editors.  NovaOS has no IMEs: keyboard input
 * arrives as characters, so windows have no input context and the
 * composition calls have nothing to work on.
 */
#include <windows.h>

#define IMMAPI __declspec(dllexport)
typedef HANDLE HIMC;
typedef HANDLE HKL_;
#define VK_PROCESSKEY_ 0xE5

/* DIAGNOSTIC (OBS keyboard investigation; removed before merging): which
 * of these Qt calls, on user32's trace ring */
static void kd(const char *what, ULONG_PTR a, ULONG_PTR b)
{
    static void (*f)(const char *);
    if (!f) {
        HMODULE u = GetModuleHandleA("user32.dll");
        f = u ? (void (*)(const char *))GetProcAddress(u, "NovaKdLog") : NULL;
        if (!f) return;
    }
    char s[64];
    int n = 0;
    while (*what && n < 20) s[n++] = *what++;
    for (int k = 0; k < 2; k++) {
        ULONG_PTR v = k ? b : a;
        s[n++] = ' ';
        char t[16];
        int m = 0;
        do { t[m++] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v && m < 16);
        while (m) s[n++] = t[--m];
    }
    s[n++] = '\n';
    s[n] = 0;
    f(s);
}

IMMAPI HIMC WINAPI ImmGetContext(HWND w) { kd("Igc", (ULONG_PTR)w, 0); return 0; }
IMMAPI BOOL WINAPI ImmReleaseContext(HWND w, HIMC c) { (void)w; (void)c; return TRUE; }
IMMAPI HIMC WINAPI ImmCreateContext(void) { return 0; }
IMMAPI BOOL WINAPI ImmDestroyContext(HIMC c) { (void)c; return FALSE; }
IMMAPI HIMC WINAPI ImmAssociateContext(HWND w, HIMC c) { kd("Iac", (ULONG_PTR)w, (ULONG_PTR)c); return 0; }
IMMAPI BOOL WINAPI ImmAssociateContextEx(HWND w, HIMC c, DWORD flags) { kd("Iacx", (ULONG_PTR)w, flags); (void)c; return TRUE; }
IMMAPI HWND WINAPI ImmGetDefaultIMEWnd(HWND w) { (void)w; return 0; }
IMMAPI BOOL WINAPI ImmIsIME(HKL_ kl) { (void)kl; return FALSE; }
IMMAPI BOOL WINAPI ImmDisableIME(DWORD tid) { (void)tid; return TRUE; }
/* the legacy (pre-TSF) IMEs, of which there are none */
IMMAPI BOOL WINAPI ImmDisableLegacyIME(void) { return TRUE; }
IMMAPI BOOL WINAPI ImmDisableTextFrameService(DWORD tid) { (void)tid; return TRUE; }
IMMAPI UINT WINAPI ImmGetIMEFileNameA(HKL_ kl, LPSTR buf, UINT n) { (void)kl; if (buf && n) buf[0] = 0; return 0; }
IMMAPI BOOL WINAPI ImmGetOpenStatus(HIMC c) { (void)c; return FALSE; }
IMMAPI BOOL WINAPI ImmSetOpenStatus(HIMC c, BOOL open) { (void)c; (void)open; return FALSE; }
IMMAPI BOOL WINAPI ImmGetConversionStatus(HIMC c, LPDWORD conv, LPDWORD sent)
{ (void)c; if (conv) *conv = 0; if (sent) *sent = 0; return FALSE; }
IMMAPI BOOL WINAPI ImmSetConversionStatus(HIMC c, DWORD conv, DWORD sent) { (void)c; (void)conv; (void)sent; return FALSE; }
IMMAPI LONG WINAPI ImmGetCompositionStringW(HIMC c, DWORD index, LPVOID buf, DWORD n)
{ (void)c; (void)index; (void)buf; (void)n; return 0; }
IMMAPI LONG WINAPI ImmGetCompositionStringA(HIMC c, DWORD index, LPVOID buf, DWORD n)
{ (void)c; (void)index; (void)buf; (void)n; return 0; }
IMMAPI BOOL WINAPI ImmSetCompositionStringW(HIMC c, DWORD index, LPVOID comp, DWORD nc, LPVOID read, DWORD nr)
{ (void)c; (void)index; (void)comp; (void)nc; (void)read; (void)nr; return FALSE; }
IMMAPI BOOL WINAPI ImmSetCompositionStringA(HIMC c, DWORD index, LPVOID comp, DWORD nc, LPVOID read, DWORD nr)
{ (void)c; (void)index; (void)comp; (void)nc; (void)read; (void)nr; return FALSE; }
IMMAPI BOOL WINAPI ImmGetCompositionWindow(HIMC c, LPVOID form) { (void)c; (void)form; return FALSE; }
IMMAPI BOOL WINAPI ImmSetCompositionWindow(HIMC c, LPVOID form) { kd("Iscw", (ULONG_PTR)c, 0); (void)form; return FALSE; }
IMMAPI BOOL WINAPI ImmGetCandidateWindow(HIMC c, DWORD i, LPVOID form) { (void)c; (void)i; (void)form; return FALSE; }
IMMAPI BOOL WINAPI ImmSetCandidateWindow(HIMC c, LPVOID form) { (void)c; (void)form; return FALSE; }
IMMAPI BOOL WINAPI ImmGetCompositionFontW(HIMC c, LPLOGFONTW lf) { (void)c; (void)lf; return FALSE; }
IMMAPI BOOL WINAPI ImmSetCompositionFontW(HIMC c, LPLOGFONTW lf) { (void)c; (void)lf; return FALSE; }
IMMAPI BOOL WINAPI ImmSetCompositionFontA(HIMC c, LPVOID lf) { (void)c; (void)lf; return FALSE; }
IMMAPI BOOL WINAPI ImmNotifyIME(HIMC c, DWORD action, DWORD index, DWORD value)
{ kd("Inot", action, index); (void)c; (void)value; return FALSE; }
IMMAPI LRESULT WINAPI ImmEscapeW(HKL_ kl, HIMC c, UINT esc, LPVOID data) { (void)kl; (void)c; (void)esc; (void)data; return 0; }
IMMAPI LRESULT WINAPI ImmEscapeA(HKL_ kl, HIMC c, UINT esc, LPVOID data) { (void)kl; (void)c; (void)esc; (void)data; return 0; }
IMMAPI DWORD WINAPI ImmGetProperty(HKL_ kl, DWORD index) { (void)kl; (void)index; return 0; }
IMMAPI UINT WINAPI ImmGetVirtualKey(HWND w) { kd("Igvk", (ULONG_PTR)w, 0); return VK_PROCESSKEY_; }
IMMAPI DWORD WINAPI ImmGetCandidateListW(HIMC c, DWORD i, LPVOID list, DWORD n) { (void)c; (void)i; (void)list; (void)n; return 0; }
IMMAPI DWORD WINAPI ImmGetCandidateListCountW(HIMC c, LPDWORD count) { (void)c; if (count) *count = 0; return 0; }
IMMAPI UINT WINAPI ImmGetDescriptionW(HKL_ kl, LPWSTR s, UINT n) { (void)kl; if (s && n) s[0] = 0; return 0; }
IMMAPI UINT WINAPI ImmGetIMEFileNameW(HKL_ kl, LPWSTR s, UINT n) { (void)kl; if (s && n) s[0] = 0; return 0; }
IMMAPI BOOL WINAPI ImmSimulateHotKey(HWND w, DWORD id) { (void)w; (void)id; return FALSE; }
IMMAPI DWORD WINAPI ImmGetIMCLockCount(HIMC c) { (void)c; return 0; }
IMMAPI LPVOID WINAPI ImmLockIMC(HIMC c) { (void)c; return 0; }
IMMAPI BOOL WINAPI ImmUnlockIMC(HIMC c) { (void)c; return FALSE; }
IMMAPI BOOL WINAPI ImmRequestMessageW(HIMC c, WPARAM wp, LPARAM lp) { (void)c; (void)wp; (void)lp; return FALSE; }
