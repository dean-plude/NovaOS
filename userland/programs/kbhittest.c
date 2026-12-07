/* <conio.h>'s _kbhit and _getch on the console's input records, as
 * Windows' CRT: only a key pressed with a character counts as one waiting.
 * A key release (the Enter that started a program, let go after it was
 * read) or Shift alone must not, or a program that polls _kbhit and then
 * reads with _getch (ffmpeg's 'q' between frames) waits for a key. */
#include <windows.h>
#include <stdio.h>
#include <conio.h>
typedef struct {
    WORD EventType;
    struct { BOOL KeyDown; WORD RepeatCount, VirtualKeyCode, VirtualScanCode; WCHAR UnicodeChar; DWORD ControlKeyState; } Key;
} KeyRecord;
BOOL WINAPI WriteConsoleInputW(HANDLE h, const KeyRecord *rec, DWORD n, LPDWORD written);
static int passed, failed;
#define CHECK(name, ok) do { if (ok) passed++; else { failed++; printf("FAIL: %s\n", name); } } while (0)
static HANDLE in;

static BOOL key(WORD vk, WCHAR ch, BOOL down)
{
    KeyRecord r = { 1 /* KEY_EVENT */, { down, 1, vk, 0, ch, 0 } };
    DWORD n = 0;
    return WriteConsoleInputW(in, &r, 1, &n) && n == 1;
}

int main(void)
{
    in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD n = 0;
    CHECK("flush input", FlushConsoleInputBuffer(in));
    CHECK("nothing waiting", !_kbhit());
    CHECK("write Enter's release", key(VK_RETURN, L'\r', FALSE));
    CHECK("a release is an event", GetNumberOfConsoleInputEvents(in, &n) && n == 1);
    CHECK("a release is not a key waiting", !_kbhit());
    CHECK("write Shift pressed", key(VK_SHIFT, 0, TRUE));
    CHECK("Shift alone is not a key waiting", !_kbhit());
    CHECK("write q pressed and released", key('Q', L'q', TRUE) && key('Q', L'q', FALSE));
    CHECK("q is a key waiting", _kbhit());
    CHECK("_getch reads q past the others", _getch() == 'q');
    CHECK("no key waiting after it", !_kbhit());
    CHECK("flush the rest", FlushConsoleInputBuffer(in) && GetNumberOfConsoleInputEvents(in, &n) && n == 0);
    printf("kbhittest: %d passed, %d failed\n", passed, failed);
    return failed != 0;
}
