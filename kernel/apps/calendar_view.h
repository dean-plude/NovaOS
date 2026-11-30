/* Calendar state and painter, independent of the window and the clock source. */
#pragma once

#ifndef CALENDAR_WIN32
#include "../gdi/gdi.h"
#endif
#include "../../include/nova_wm_calendar.h"

enum {
    CALENDAR_PANEL_WIDTH = 230,
    CALENDAR_CELL = 52,
    CALENDAR_CLIENT_WIDTH = CALENDAR_PANEL_WIDTH + 24 + 7 * CALENDAR_CELL + 24,
};

typedef struct { int year, month; } CalendarMonth;
typedef struct { int year, month, day, hour, minute; } CalendarTime;
typedef int (*CalendarFormat)(char *buffer, size_t size, const char *format, ...);

/* The navigation buttons use window-client coordinates, like mouse input. */
GdiRect CalendarMonthButton(int client_width, bool next);
void CalendarMoveMonth(CalendarMonth *month, int direction);  /* one month, -1 or +1 */

/* Paint a snapshot of valid local time with a snprintf-compatible formatter. */
void CalendarPaint(const CalendarMonth *month, GdiRect client, CalendarTime now, CalendarFormat format);

/* A valid snapshot has a navigable month and a complete local civil time. */
bool CalendarPaintSnapshotValid(const NovaWmCalendarPaint *snapshot);
bool CalendarPaintSnapshot(const NovaWmCalendarPaint *snapshot, GdiRect client, CalendarFormat format);

void CalendarDrawIcon(int x, int y, int size);
