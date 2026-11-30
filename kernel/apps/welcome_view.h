/* Shared geometry and pixels for the Welcome wizard. */
#pragma once
#include "../gdi/gdi.h"
#include "../../include/nova_wm_welcome.h"

#define WELCOME_WIDTH  720
#define WELCOME_HEIGHT 480
#define WELCOME_SIDE_W 200
#define WELCOME_PAD    28
#define WELCOME_LIST_ROW_H 26

typedef void (*WelcomeDrawIcon)(void *context, int x, int y, int size);
typedef const char *(*WelcomeRowName)(const void *context, unsigned index);
typedef void (*WelcomeExportIcon)(uint32_t scale, NovaWmIconPaint *icon, uint32_t *pixels);

GdiRect WelcomeNextRect(GdiRect client);
GdiRect WelcomeBackRect(GdiRect client);
GdiRect WelcomeTimezoneList(GdiRect client);
void WelcomePaintTimezone(GdiRect client, bool shortcut, const char *headline, const char *find,
                          unsigned rows, unsigned selected, WelcomeRowName row, const void *context);
GdiRect WelcomeKeyboardList(GdiRect client);
void WelcomePaintKeyboard(GdiRect client, bool shortcut, unsigned rows, unsigned selected,
                          WelcomeRowName row_name, const void *context,
                          const NovaWmWelcomeGlyph *test, unsigned test_count);
int WelcomeModeColumns(void);
GdiRect WelcomeModeChip(int index);
void WelcomePaintDisplay(GdiRect client, const NovaWmWelcomeDisplay *display);
void WelcomePaintFinish(GdiRect client, const NovaWmWelcomeFinish *finish);
bool WelcomeSnapshotEligible(unsigned page, bool first, bool tz_only, bool kbd_only);
bool WelcomeNameValid(const char *name, unsigned length, char *trimmed);
void WelcomePaintButton(GdiRect rect, const char *label, bool primary, bool enabled);
void WelcomeWrapText(int x, int y, int width, const char *text, GdiColor color);
void WelcomePaintSidebar(GdiRect client, unsigned page, bool shortcut,
                         WelcomeDrawIcon draw_icon, void *context);
void WelcomePaintEarly(GdiRect client, unsigned page, bool first, const char *name,
                       unsigned name_bytes, WelcomeDrawIcon draw_icon, void *context);

/* The icon callback emits the stock Welcome icon from a trusted asset.
 * Capacity includes its full scale-specific tail even for fallback icons. */
bool WelcomeMakePaintSnapshot(GdiRect client, unsigned page, const char *name, unsigned name_bytes,
                              uint64_t generation, unsigned scale, WelcomeExportIcon export_icon,
                              void *dst, size_t capacity, size_t *written);
bool WelcomeMakeTimezoneSnapshot(GdiRect client, bool shortcut, const NovaWmWelcomeTimezone *timezone,
                                 uint64_t generation, unsigned scale, WelcomeExportIcon export_icon,
                                 void *dst, size_t capacity, size_t *written);
bool WelcomeMakePageSnapshot(GdiRect client, unsigned page, bool shortcut, const void *page_data,
                             uint64_t generation, unsigned scale, WelcomeExportIcon export_icon,
                             void *dst, size_t capacity, size_t *written);
size_t WelcomePaintPacketBytes(const NovaWmWelcomePaint *paint);
bool WelcomePaintSnapshot(const void *packet, size_t bytes, uint64_t expected_generation,
                          GdiRect client);
