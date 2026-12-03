/* Calendar paint state for the private Ring 3 compositor protocol. */
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct NovaWmCalendarPaint {
    int32_t view_year, view_month;
    int32_t local_year, local_month, local_day, local_hour, local_minute;
    uint32_t reserved;
} NovaWmCalendarPaint;

_Static_assert(sizeof(NovaWmCalendarPaint) == 32, "WM Calendar paint ABI");
_Static_assert(offsetof(NovaWmCalendarPaint, reserved) == 28, "WM Calendar paint layout");
