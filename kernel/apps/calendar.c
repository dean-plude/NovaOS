/*
 * calendar.c — Calendar: clock panel and a month view from the RTC
 */

#include "apps.h"
#include "calendar_view.h"
#include "calendar_snapshot.h"
#include "../mm/vmm.h"
#include "../ke/printf.h"
#include "../hal/rtc.h"
#include "../ke/timezone.h"

static CalendarTime local_time(void)
{
    RtcTime now;
    TzLocalNow(&now);
    return (CalendarTime){ now.year, now.month, now.day, now.hour, now.minute };
}

static void cal_paint(WND *w)
{
    CalendarPaint(w->user, WmClientRect(w), local_time(), ksnprintf);
}

bool CalendarIsWindow(const WND *w)
{
    return w && w->app == APP_CALENDAR && w->on_paint == cal_paint && w->user;
}

bool CalendarDescribePaint(const WND *w, NovaWmCalendarPaint *snapshot)
{
    if (!CalendarIsWindow(w)) return false;
    const CalendarMonth *month = w->user;
    CalendarTime now = local_time();
    NovaWmCalendarPaint current = {
        .view_year = month->year, .view_month = month->month,
        .local_year = now.year, .local_month = now.month, .local_day = now.day,
        .local_hour = now.hour, .local_minute = now.minute,
    };
    if (!CalendarPaintSnapshotValid(&current)) return false;
    *snapshot = current;
    return true;
}

static void cal_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    CalendarMonth *cal = w->user;
    GdiRect c = WmClientRect(w);
    if (msg != WM_MOUSE_DOWN && msg != WM_MOUSE_DBLCLK) return;
    if (UiHit(CalendarMonthButton(c.w, false), x, y)) CalendarMoveMonth(cal, -1);
    if (UiHit(CalendarMonthButton(c.w, true), x, y)) CalendarMoveMonth(cal, +1);
}

static void cal_key(WND *w, const KeyEvent *k)
{
    CalendarMonth *cal = w->user;
    if (!k->extended) return;
    if (k->scancode == KEY_LEFT || k->scancode == KEY_PGUP)  CalendarMoveMonth(cal, -1);
    if (k->scancode == KEY_RIGHT || k->scancode == KEY_PGDN) CalendarMoveMonth(cal, +1);
    if (k->scancode == KEY_HOME) {
        RtcTime now; TzLocalNow(&now);
        cal->year = now.year; cal->month = now.month;
    }
}

static void cal_close(WND *w) { kfree(w->user); w->user = NULL; }

void CalendarOpen(void)
{
    CalendarMonth *cal = kzalloc(sizeof(*cal));
    if (!cal) return;
    RtcTime now;
    TzLocalNow(&now);
    cal->year = now.year;
    cal->month = (now.month >= 1 && now.month <= 12) ? now.month : 1;
    WND *w = AppCreateWindow(APP_CALENDAR, "Calendar", CALENDAR_CLIENT_WIDTH, 420, UI_BG);
    if (!w) { kfree(cal); return; }
    w->user     = cal;
    w->on_paint = cal_paint;
    w->on_mouse = cal_mouse;
    w->on_key   = cal_key;
    w->on_close = cal_close;
}
