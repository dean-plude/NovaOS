/* Kernel-side adapter for the Calendar client painter. */
#pragma once

#include <stdbool.h>

#include "../../include/nova_wm_calendar.h"

struct WND;

/* Call with the desktop lock. The compositor broker validates the window
 * lifetime and session before exporting its paint state. */
bool CalendarIsWindow(const struct WND *window);
bool CalendarDescribePaint(const struct WND *window, NovaWmCalendarPaint *snapshot);
