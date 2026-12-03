/* Calendar navigation, geometry and painting after the host supplies its clock. */
#include "calendar_view.h"
#include "palette.h"

static const char *g_month[12] = {
    "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December",
};
static const char *g_wday[7] = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" };
static const char *g_wday_long[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
};

/* 0 = Sunday (Sakamoto's method) */
static int day_of_week(int y, int m, int d)
{
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static int days_in(int y, int m)
{
    static const int dm[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return dm[m - 1] + (m == 2 && leap);
}

GdiRect CalendarMonthButton(int client_width, bool next)
{
    return RECT(client_width - (next ? 52 : 96), 20, 36, 32);
}

static void chevron(GdiRect b, bool right, GdiColor col)
{
    int cx = b.x + b.w / 2, cy = b.y + b.h / 2, d = right ? 1 : -1;
    GdiLine((GdiPoint){ (cx - 2 * d) * 16, (cy - 5) * 16 }, (GdiPoint){ (cx + 3 * d) * 16, cy * 16 }, 22, col);
    GdiLine((GdiPoint){ (cx + 3 * d) * 16, cy * 16 }, (GdiPoint){ (cx - 2 * d) * 16, (cy + 5) * 16 }, 22, col);
}

void CalendarPaint(const CalendarMonth *cal, GdiRect c, CalendarTime now, CalendarFormat format)
{
    /* Clock panel */
    GdiFillRect(RECT(c.x, c.y, CALENDAR_PANEL_WIDTH, c.h), UI_PANEL);
    int h12 = now.hour % 12 ? now.hour % 12 : 12;
    char tm[16], date[48];
    format(tm, sizeof(tm), "%d:%02u %s", h12, (unsigned)now.minute, now.hour < 12 ? "AM" : "PM");
    GdiTextLarge(c.x + 24, c.y + 28, tm, UI_TEXT);
    format(date, sizeof(date), "%s,", g_wday_long[day_of_week(now.year, now.month, now.day)]);
    GdiTextT(c.x + 24, c.y + 68, date, UI_TEXT2);
    format(date, sizeof(date), "%s %u, %u", g_month[now.month - 1], (unsigned)now.day, (unsigned)now.year);
    GdiTextT(c.x + 24, c.y + 86, date, UI_TEXT2);
    GdiFillRect(RECT(c.x + 24, c.y + 124, CALENDAR_PANEL_WIDTH - 48, 1), UI_LINE);
    GdiTextBold(c.x + 24, c.y + 140, "Today", UI_TEXT);
    GdiTextT(c.x + 24, c.y + 162, "No events", UI_TEXT3);

    /* Month header */
    int gx = c.x + CALENDAR_PANEL_WIDTH + 24;
    char head[32];
    format(head, sizeof(head), "%s %d", g_month[cal->month - 1], cal->year);
    GdiTextLarge(gx, c.y + 20, head, UI_TEXT);
    GdiRect rp = CalendarMonthButton(c.w, false), rn = CalendarMonthButton(c.w, true);
    rp.x += c.x; rp.y += c.y; rn.x += c.x; rn.y += c.y;
    GdiRoundRect(rp, 4, UI_CARD, GDI_TRANSPARENT);
    GdiRoundRect(rn, 4, UI_CARD, GDI_TRANSPARENT);
    chevron(rp, false, UI_TEXT);
    chevron(rn, true, UI_TEXT);

    /* Grid */
    int gy = c.y + 74;
    for (int i = 0; i < 7; i++)
        GdiTextCenter(gx + i * CALENDAR_CELL, gy, CALENDAR_CELL, g_wday[i], UI_TEXT3);
    gy += 28;
    int first = day_of_week(cal->year, cal->month, 1);
    int ndays = days_in(cal->year, cal->month);
    for (int d = 1; d <= ndays; d++) {
        int slot = first + d - 1;
        int x = gx + (slot % 7) * CALENDAR_CELL, y = gy + (slot / 7) * CALENDAR_CELL;
        bool today = (d == now.day && cal->month == now.month && cal->year == now.year);
        char num[4];
        format(num, sizeof(num), "%d", d);
        if (today) GdiFillCircle(x + CALENDAR_CELL / 2, y + CALENDAR_CELL / 2 - 1, 18, UI_ACCENT);
        GdiTextCenter(x, y + (CALENDAR_CELL - GDI_FONT_H) / 2, CALENDAR_CELL, num, today ? GDI_BLACK : UI_TEXT);
    }
}

bool CalendarPaintSnapshotValid(const NovaWmCalendarPaint *s)
{
    return s && !s->reserved &&
           s->view_year >= 1 && s->view_year <= (int)UINT16_MAX &&
           s->view_month >= 1 && s->view_month <= 12 &&
           s->local_year >= 1 && s->local_year <= (int)UINT16_MAX &&
           s->local_month >= 1 && s->local_month <= 12 &&
           s->local_day >= 1 && s->local_day <= days_in(s->local_year, s->local_month) &&
           s->local_hour >= 0 && s->local_hour < 24 &&
           s->local_minute >= 0 && s->local_minute < 60;
}

bool CalendarPaintSnapshot(const NovaWmCalendarPaint *s, GdiRect client, CalendarFormat format)
{
    if (!CalendarPaintSnapshotValid(s)) return false;
    CalendarMonth month = { s->view_year, s->view_month };
    CalendarTime local = { s->local_year, s->local_month, s->local_day, s->local_hour, s->local_minute };
    CalendarPaint(&month, client, local, format);
    return true;
}

static GdiPoint icon_point(int x, int y, int size, int px, int py)
{
    return (GdiPoint){ x * 16 + size * 16 * px / 100, y * 16 + size * 16 * py / 100 };
}

void CalendarDrawIcon(int x, int y, int size)
{
    GdiRoundGradV(RECT(x, y, size, size), size * 22 / 100,
                  GDI_C(0xFF, 0x7A, 0x6E), GDI_C(0xE0, 0x3C, 0x3C));
    int stroke = size * 16 * 8 / 100;
    if (stroke < 22) stroke = 22;
    GdiPoint tl = icon_point(x, y, size, 20, 26), tr = icon_point(x, y, size, 80, 26);
    GdiPoint br = icon_point(x, y, size, 80, 80), bl = icon_point(x, y, size, 20, 80);
    GdiLine(tl, tr, stroke, GDI_WHITE);
    GdiLine(tr, br, stroke, GDI_WHITE);
    GdiLine(br, bl, stroke, GDI_WHITE);
    GdiLine(bl, tl, stroke, GDI_WHITE);
    GdiLine(icon_point(x, y, size, 20, 42), icon_point(x, y, size, 80, 42), stroke, GDI_WHITE);
    GdiLine(icon_point(x, y, size, 36, 18), icon_point(x, y, size, 36, 32), stroke, GDI_WHITE);
    GdiLine(icon_point(x, y, size, 64, 18), icon_point(x, y, size, 64, 32), stroke, GDI_WHITE);

    if (size >= 36) GdiTextCenter(x, y + size * 61 / 100 - GDI_FONT_H / 2, size, "31", GDI_WHITE);
    else {
        for (int i = 0; i < 3; i++)
            GdiFillCircle(x + size * (34 + 16 * i) / 100, y + size * 62 / 100, size > 20 ? 2 : 1, GDI_WHITE);
    }
}

void CalendarMoveMonth(CalendarMonth *cal, int dir)
{
    cal->month += dir;
    if (cal->month < 1)  { cal->month = 12; cal->year--; }
    if (cal->month > 12) { cal->month = 1;  cal->year++; }
}
