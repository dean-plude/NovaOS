/*
 * pages.h — Settings' pages in files of their own (bluetooth.c, apps.c,
 *           firewall.c, newnet.c, update.c) for its frame (programs/novasettings.c)
 *
 * Each Paint draws the page's content at (x, y) on, @w wide, and returns
 * its bottom; Mouse gets a press at (x, y) with the page's origin
 * (px, py) and width; Key's true: taken; Tick's true: draw it again.
 */
#pragma once

#include <novaui.h>

int  BluetoothPagePaint(int x, int y, int w);
void BluetoothPageMouse(int px, int py, int pw, int x, int y);
bool BluetoothPageKey(const KeyEvent *k);
bool BluetoothPageTick(void);
void BluetoothPageReset(void);           /* another page was opened */

int  AppsPagePaint(int x, int y, int w);
void AppsPageMouse(int px, int py, int pw, int x, int y);
bool AppsPageKey(const KeyEvent *k);
bool AppsPageTick(void);

int  FirewallPagePaint(int x, int y, int w);
void FirewallPageMouse(int px, int py, int pw, int x, int y);
bool FirewallPageTick(void);

/* A new network's question, if it waits (newnet.c), in a window of its own:
 * 0 it does not, 1 it is open, 2 in another process already */
int  NetworkAsk(void);

int  UpdatePagePaint(int x, int y, int w);
void UpdatePageMouse(int px, int py, int pw, int x, int y);
bool UpdatePageTick(void);
void UpdatePageOpened(void);             /* the first look checks */

/* True every @hundredths of a second (each caller has its own @last) */
static inline bool PageEvery(UINT64 *last, UINT32 hundredths)
{
    UINT64 now = UiTicks();
    if (*last && now - *last < hundredths) return false;
    *last = now | 1;
    return true;
}

/* A number for what a page shows, to notice that it changed (FNV-1a) */
static inline UINT32 PageHash(UINT32 h, const void *data, size_t n)
{
    const UINT8 *p = data;
    if (!h) h = 2166136261u;
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}
