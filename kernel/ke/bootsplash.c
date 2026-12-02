#include "bootsplash.h"
#include "scheduler.h"
#include "printf.h"
#include "../hal/framebuffer.h"
#include "../arch/x86_64/cpu.h"

#define SPLASH_BG FB_COLOR(0x08, 0x0D, 0x18)
#define SPLASH_WHITE FB_COLOR(0xE8, 0xF0, 0xFA)
#define SPLASH_MUTED FB_COLOR(0x9A, 0xA9, 0xBD)

#include "boot_logo.inc"

static volatile bool g_revealed;
static volatile bool g_active;
static unsigned g_frame;

static void splash_frame(unsigned frame)
{
    FbRawSurface fb;
    fb_get_raw(&fb);
    int cx = fb.width / 2, cy = fb.height / 2;
    fb_clear(SPLASH_BG);

    /* Generated raster artwork, rendered as an actual centered image. */
    const int logo_size = 128;
    fb_blit_rgb565(cx - logo_size / 2, cy - logo_size / 2,
                   logo_size, logo_size, g_boot_logo);

    static const char *const dots[] = { ".    ", " .   ", "  .  ", "   . ", "    .", "   . ", "  .  ", " .   " };
    fb_draw_string(cx - 20, cy + logo_size / 2 + 28, dots[(frame / 8) & 7], SPLASH_WHITE, SPLASH_BG);
    fb_draw_string(cx - 32, cy + logo_size / 2 + 58, "LuceOS", SPLASH_WHITE, SPLASH_BG);
    fb_draw_string(cx - 104, (int)fb.height - 44, "Press ESC to show boot messages", SPLASH_MUTED, SPLASH_BG);
}

void BootSplashProgress(void)
{
    /* Boot setup runs with interrupts masked, so the scheduler animation
     * thread cannot tick yet. Advance the loading motif as boot log lines
     * arrive; the thread takes over once the normal tick is active. */
    if (__atomic_load_n(&g_active, __ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&g_revealed, __ATOMIC_ACQUIRE) && fb_available()) {
        FbRawSurface fb;
        fb_get_raw(&fb);
        int cx = fb.width / 2, cy = fb.height / 2;
        fb_fill_rect(cx - 24, cy + 128 / 2 + 26, 48, 20, SPLASH_BG);
        static const char *const dots[] = { ".    ", " .   ", "  .  ", "   . ", "    .", "   . ", "  .  ", " .   " };
        fb_draw_string(cx - 20, cy + 128 / 2 + 28, dots[(++g_frame / 8) & 7], SPLASH_WHITE, SPLASH_BG);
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
