#include "bootsplash.h"
#include "scheduler.h"
#include "printf.h"
#include "../hal/framebuffer.h"
#include "../arch/x86_64/cpu.h"

#define SPLASH_BG FB_COLOR(0x08, 0x0D, 0x18)
#define SPLASH_WHITE FB_COLOR(0xE8, 0xF0, 0xFA)
#define SPLASH_MUTED FB_COLOR(0x9A, 0xA9, 0xBD)

#include "boot_logo.inc"

enum {
    LOGO_SIZE = 128,
    LOGO_SCALE = 3,
    STATUS_SCALE = 2,
    STATUS_CELL_W = 8 * STATUS_SCALE,
    STATUS_CELL_H = 16 * STATUS_SCALE,
    DOTS_GAP = 28,
    NAME_GAP = 14,
    HINT_BOTTOM = 44,
};

typedef struct {
    int center_x;
    int logo_scale;
    int logo_y;
    int dots_y;
    int hint_y;
} SplashLayout;

static volatile bool g_revealed;
static volatile bool g_active;
static unsigned g_frame;

static SplashLayout splash_layout(void)
{
    FbRawSurface fb;
    fb_get_raw(&fb);
    int hint_y = fb.height - HINT_BOTTOM;
    int logo_bottom = hint_y - DOTS_GAP - NAME_GAP - 2 * STATUS_CELL_H - 8;
    int logo_room = fb.width < logo_bottom ? fb.width : logo_bottom;
    int scale = logo_room / LOGO_SIZE;
    if (scale > LOGO_SCALE) scale = LOGO_SCALE;
    if (scale < 1) scale = 1;
    int size = LOGO_SIZE * scale;
    int top = (fb.height - size) / 2;
    if (top + size > logo_bottom) top = logo_bottom - size;
    if (top < 0) top = 0;
    return (SplashLayout){fb.width / 2, scale, top, top + size + DOTS_GAP, hint_y};
}

static void draw_dots(const SplashLayout *layout, unsigned frame)
{
    static const char *const dots[] = { ".    ", " .   ", "  .  ", "   . ", "    .", "   . ", "  .  ", " .   " };
    fb_draw_string_scaled(layout->center_x - 5 * STATUS_CELL_W / 2, layout->dots_y,
                          dots[(frame / 8) & 7], STATUS_SCALE, SPLASH_WHITE, SPLASH_BG);
}

static void splash_frame(unsigned frame)
{
    SplashLayout layout = splash_layout();
    int size = LOGO_SIZE * layout.logo_scale;
    fb_clear(SPLASH_BG);
    fb_blit_rgb565(layout.center_x - size / 2, layout.logo_y, LOGO_SIZE, LOGO_SIZE,
                   layout.logo_scale, g_boot_logo);
    draw_dots(&layout, frame);
    fb_draw_string_scaled(layout.center_x - 6 * STATUS_CELL_W / 2, layout.dots_y + STATUS_CELL_H + NAME_GAP,
                          "LuceOS", STATUS_SCALE, SPLASH_WHITE, SPLASH_BG);
    fb_draw_string(layout.center_x - 104, layout.hint_y, "Press ESC to show boot messages", SPLASH_MUTED, SPLASH_BG);
}

void BootSplashProgress(void)
{
    /* Boot setup runs with interrupts masked, so the scheduler animation
     * thread cannot tick yet. Advance the loading motif as boot log lines
     * arrive; the thread takes over once the normal tick is active. */
    if (__atomic_load_n(&g_active, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&g_revealed, __ATOMIC_ACQUIRE) && fb_available()) {
        SplashLayout layout = splash_layout();
        draw_dots(&layout, ++g_frame);
    }
}

static void show_boot_messages(void)
{
    __atomic_store_n(&g_revealed, true, __ATOMIC_RELEASE);
    size_t n = 0;
    const char *log = klog_boot_text(&n);
    fb_clear(FB_BOOT_BG);
    fb_set_colors(FB_BOOT_FG, FB_BOOT_BG);
    for (size_t i = 0; i < n; i++) fb_putc(log[i]);
    kprintf_set_fb_enabled(true);
}

static void splash_thread(void *arg)
{
    (void)arg;
    unsigned frame = 0;
    while (__atomic_load_n(&g_active, __ATOMIC_ACQUIRE)) {
        /* Firmware leaves the PS/2 keyboard scanning. Consume its early
         * bytes here until the normal input stack takes over. */
        while (inb(0x64) & 1) {
            UINT8 sc = inb(0x60);
            if (sc == 0x01) { show_boot_messages(); return; }
        }
        if (__atomic_load_n(&g_revealed, __ATOMIC_ACQUIRE)) return;
        splash_frame(frame++);
        sched_sleep_until(NULL, sched_ticks() + 8);
    }
}

void BootSplashStart(void)
{
    if (!fb_available()) return;
    kprintf_set_fb_enabled(false);
    __atomic_store_n(&g_revealed, false, __ATOMIC_RELAXED);
    __atomic_store_n(&g_active, true, __ATOMIC_RELEASE);
    g_frame = 0;
    splash_frame(0);
    sched_create_pinned_thread("bootsplash", splash_thread, NULL, PRIO_DEVICE, THREAD_STACK_SIZE);
}

void BootSplashStop(void)
{
    __atomic_store_n(&g_active, false, __ATOMIC_RELEASE);
}
