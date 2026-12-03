#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

enum { ADD_PAIR = 1, RESIZE_PAIR, REMOVE_PAIR, FINISH };
static HWND guard, pair[2];
static unsigned batches, cycles, batch, stage, failed;
static unsigned painted[2];
static BOOL held;
static const char window_class[] = "NovaWmStress";

static void fail(const char *operation)
{
    printf("WMSTRESS ERROR %s, batch %u stage %u\n", operation, batch, stage);
    fflush(stdout);
    failed = 1;
    PostQuitMessage(1);
}

static COLORREF color(unsigned side)
{
    if (!held) return side ? RGB(193, 76, 117) : RGB(41, 129, 193);
    if (stage == RESIZE_PAIR)
        return side ? RGB(160 + 7 * batch, 24, 94) : RGB(90, 31 + 7 * batch, 211);
    return side ? RGB(51, 131 + 8 * batch, 62) : RGB(40 + 7 * batch, 90, 191);
}

static BOOL paint(HWND wnd, unsigned side)
{
    unsigned previous = painted[side];
    return InvalidateRect(wnd, NULL, FALSE) && UpdateWindow(wnd) && painted[side] > previous;
}

static BOOL create_pair(HINSTANCE instance)
{
    for (unsigned side = 0; side < 2; side++) {
        pair[side] = CreateWindowExA(0, window_class, side ? "WM stress front" : "WM stress back",
                                    WS_OVERLAPPEDWINDOW, side ? 405 : 240, side ? 255 : 155,
                                    510, 330, NULL, NULL, instance, NULL);
        if (!pair[side]) return FALSE;
        ShowWindow(pair[side], SW_SHOWNA);
        if (!paint(pair[side], side)) return FALSE;
    }
    return TRUE;
}

static BOOL resize_pair(void)
{
    for (unsigned side = 0; side < 2; side++) {
        if (!SetWindowPos(pair[side], NULL, 0, 0, side ? 610 : 510, side ? 420 : 470,
                          SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) ||
            !paint(pair[side], side))
            return FALSE;
    }
    return TRUE;
}

static BOOL remove_pair(void)
{
    for (int side = 1; side >= 0; side--) {
        HWND old = pair[side];
        if (!DestroyWindow(old) || IsWindow(old)) return FALSE;
        pair[side] = NULL;
    }
    return IsWindow(guard);
}

static void command(unsigned action)
{
    if (action == ADD_PAIR && batch < batches && !stage) {
        HINSTANCE instance = GetModuleHandleA(NULL);
        batch++;
        DWORD start = GetTickCount();
        for (unsigned cycle = 0; cycle < cycles; cycle++)
            if (!create_pair(instance) || !resize_pair() || !remove_pair()) {
                fail("churn");
                return;
            }
        printf("WMSTRESS PERF batch=%u churn_ms=%lu\n", batch, (unsigned long)(GetTickCount() - start));
        printf("WMSTRESS batch %u churned %u pairs\n", batch, cycles);
        fflush(stdout);
        held = TRUE;
        stage = ADD_PAIR;
        if (!create_pair(instance)) fail("create held pair");
        else printf("WMSTRESS batch %u held pair\n", batch);
    } else if (action == RESIZE_PAIR && stage == ADD_PAIR) {
        stage = RESIZE_PAIR;
        if (!resize_pair()) fail("resize held pair");
        else printf("WMSTRESS batch %u resized pair\n", batch);
    } else if (action == REMOVE_PAIR && stage == RESIZE_PAIR) {
        if (!remove_pair()) fail("remove held pair");
        else {
            stage = 0;
            held = FALSE;
            printf("WMSTRESS batch %u removed pair\n", batch);
        }
    } else if (action == FINISH && batch == batches && !stage) {
        if (!DestroyWindow(guard) || IsWindow(guard)) fail("remove guard");
        else printf("WMSTRESS finished %u batches\n", batch);
    }
    fflush(stdout);
}

static LRESULT CALLBACK window_message(HWND wnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_PAINT) {
        PAINTSTRUCT update;
        HDC dc = BeginPaint(wnd, &update);
        unsigned side = wnd == pair[1];
        HBRUSH brush = CreateSolidBrush(wnd == guard ? RGB(118, 53, 147) : color(side));
        if (!dc || !brush || !FillRect(dc, &update.rcPaint, brush)) fail("paint");
        else if (wnd != guard && !IsRectEmpty(&update.rcPaint)) painted[side]++;
        if (brush) DeleteObject(brush);
        EndPaint(wnd, &update);
        return 0;
    }
    if (wnd == guard && message == WM_HOTKEY) {
        command((unsigned)wp);
        return 0;
    }
    if (wnd == guard && message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(wnd, message, wp, lp);
}

static unsigned bounded(const char *text, unsigned limit)
{
    char *end;
    unsigned long value = strtoul(text, &end, 10);
    return value && value <= limit && !*end ? (unsigned)value : 0;
}

int main(int argc, char **argv)
{
    if (argc != 3 || !(batches = bounded(argv[1], 8)) || !(cycles = bounded(argv[2], 16))) return 1;
    Sleep(5000);                  /* let the host close Terminal before the scene starts */
    HINSTANCE instance = GetModuleHandleA(NULL);
    WNDCLASSA clazz = {
        .lpfnWndProc = window_message,
        .hInstance = instance,
        .hCursor = LoadCursorA(NULL, IDC_ARROW),
        .lpszClassName = window_class,
    };
    if (!RegisterClassA(&clazz)) return 1;
    guard = CreateWindowExA(0, window_class, "WM stress guard", WS_OVERLAPPEDWINDOW,
                            1250, 155, 320, 200, NULL, NULL, instance, NULL);
    if (!guard) return 1;
    ShowWindow(guard, SW_SHOW);
    if (!UpdateWindow(guard)) return 1;
    for (unsigned action = ADD_PAIR; action <= FINISH; action++)
        if (!RegisterHotKey(guard, (int)action, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, VK_F5 + action)) {
            fail("register hotkey");
            return 1;
        }
    printf("WMSTRESS guard ready %u-bit\n", (unsigned)(sizeof(void *) * 8));
    fflush(stdout);

    MSG msg;
    BOOL result;
    while ((result = GetMessageA(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return failed || result < 0 ? 1 : (int)msg.wParam;
}
