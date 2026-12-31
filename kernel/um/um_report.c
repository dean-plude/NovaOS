/*
 * um_report.c — what the kernel can say about itself and the hardware, as
 * text: the reports behind nova.exe's mem, devices, dmesg, vol, sync,
 * watchdog, hwcheck, usbcheck, profile and trace
 * (NtNovaGuiCtl's SYSTEM_CTL_REPORT, userland/include/novasys.h)
 */

#include "um_internal.h"
#include "../ke/probe.h"
#include "../ke/printf.h"
#include "../ke/prof.h"
#include "../ke/smp.h"
#include "../lib/string.h"
#include "../mm/pmm.h"
#include "../mm/vmm.h"
#include "../drivers/hda.h"
#include "../drivers/i2chid.h"
#include "../drivers/sof.h"
#include "../drivers/usb.h"
#include "../drivers/virtio_input.h"
#include "../fs/persist.h"
#include "../hal/gpio.h"
#include "../hal/pci.h"
#include "../hal/watchdog.h"
#include "../wm/desktop.h"
#include "../../userland/include/novasys.h"

#define TEXT_MAX (64 * 1024)

/* A report as it is written: whole lines, what does not fit is left out */
typedef struct {
    char  *buf;
    UINT32 n, cap;
} Text;

static void say(void *ctx, const char *line)
{
    Text *t = ctx;
    UINT32 len = (UINT32)strlen(line);
    if (len + 1 > t->cap - t->n) return;
    memcpy(t->buf + t->n, line, len);
    t->n += len;
    t->buf[t->n++] = '\n';
}

static void sayf(Text *t, const char *fmt, ...)
{
    char buf[512];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    kvsnprintf(buf, sizeof(buf), fmt, ap);
    __builtin_va_end(ap);
    say(t, buf);
}

static void pad_to(char *buf, int width)
{
    int n = (int)strlen(buf);
    while (n < width) buf[n++] = ' ';
    buf[n] = '\0';
}

static void report_mem(Text *t)
{
    uint64_t total, free_p, used;
    pmm_stats(&total, &free_p, &used);
    total = pmm_ram_pages();                    /* (pmm_stats' total counts the holes too) */
    used = total > free_p ? total - free_p : 0;
    sayf(t, "Physical memory: %u MB total, %u MB used, %u MB free",
            (unsigned)(total * 4 / 1024), (unsigned)(used * 4 / 1024),
            (unsigned)(free_p * 4 / 1024));
    UINT64 files, bytes, inmem, held, gone, gone_bytes;
    FsLock();
    RamfsUsage(&files, &bytes, &inmem, &held);
    FsUnlock();
    sayf(t, "Drive C: %u files, %u MB; in memory %u MB of them, taking %u MB",
            (unsigned)files, (unsigned)(bytes >> 20), (unsigned)(inmem >> 20), (unsigned)(held >> 20));
    PersistLetGoStats(&gone, &gone_bytes);
    if (PersistDirect())
        sayf(t, "Drive C: is its disk volume: files are in memory only while open");
    else if (PersistActive())
        sayf(t, "The rest is read from the data disk when wanted (let go of so far: %u files, %u MB)",
                (unsigned)gone, (unsigned)(gone_bytes >> 20));
    UINT32 images;
    UINT64 image_bytes, reused;
    um_image_cache_stats(&images, &image_bytes, &reused);
    sayf(t, "Program images kept for sharing: %u, %u MB; loads that reused one: %u",
            (unsigned)images, (unsigned)(image_bytes >> 20), (unsigned)reused);
}

static void report_dmesg(Text *t)
{
    char *buf = kmalloc(16384);
    if (!buf) return;
    size_t n = klog_read(buf, 16384);
    /* show the last ~60 lines */
    int lines = 0;
    size_t start = n;
    while (start > 0 && lines < 60) { start--; if (buf[start] == '\n') lines++; }
    if (start > 0) start++;
    say(t, buf + start);
    kfree(buf);
}

/* devices: every PCI function found at boot and the driver that took it,
 * so a new machine shows at once what NovaOS runs on it and what it lacks
 * (docs/hardware.md) */
static const char *vendor_name(UINT16 v)
{
    switch (v) {
    case 0x8086: return "Intel";
    case 0x10EC: return "Realtek";
    case 0x1022: return "AMD";
    case 0x1002: return "AMD/ATI";
    case 0x10DE: return "NVIDIA";
    case 0x14E4: return "Broadcom";
    case 0x168C: case 0x17CB: return "Qualcomm";
    case 0x144D: return "Samsung";
    case 0x15B7: return "SanDisk/WD";
    case 0x1987: return "Phison";
    case 0x1C5C: return "SK hynix";
    case 0x1E0F: return "KIOXIA";
    case 0x1234: return "QEMU";
    case 0x1B36: return "QEMU";
    case 0x1AF4: return "virtio";
    case 0x1013: return "Cirrus";
    case 0x15AD: return "VMware";
    default:     return "";
    }
}

static void report_devices(Text *t)
{
    PciDevice d;
    const char *drv;
    int n = 0, with = 0, bridges = 0, without = 0;
    say(t, "Slot     ID         Vendor      Class                Driver");
    for (int i = 0; PciAt(i, &d, &drv); i++) {
        bool bridge = d.class_code == 0x06;
        const char *what = drv ? drv : bridge ? "(bridge)" : "no driver";
        n++;
        if (drv) with++;
        else if (bridge) bridges++;
        else without++;
        char line[160];
        int k = ksnprintf(line, sizeof(line), "%02x:%02x.%x  %04x:%04x  %s", d.bus, d.dev, d.func,
                          d.vendor, d.device, vendor_name(d.vendor));
        pad_to(line, k - (int)strlen(vendor_name(d.vendor)) + 12);    /* (ksnprintf has no %-12s) */
        k = (int)strlen(line);
        ksnprintf(line + k, sizeof(line) - k, "%s", PciClassName(&d));
        pad_to(line, k + 21);
        k = (int)strlen(line);
        ksnprintf(line + k, sizeof(line) - k, "%s", what);
        say(t, line);
    }
    sayf(t, "devices: %d PCI functions, %d with a driver, %d bridges, %d without a driver",
            n, with, bridges, without);
}

/* usbcheck: the USB HID report parser on devices QEMU doesn't have
 * (media keys, five-button mice with a horizontal wheel, pens with tilt),
 * and the virtio-input pen and tablet decoding */
static void report_usbcheck(Text *t)
{
    int failed = UsbHidSelfCheck(say, t);
    int vfailed = VirtioInputSelfCheck(say, t);
    failed = failed < 0 || vfailed < 0 ? -1 : failed + vfailed;
    sayf(t, "usbcheck: %s, %d failed", failed ? "done" : "all passed", failed < 0 ? 1 : failed);
}

/* hwcheck: the drivers for the reference laptop's devices QEMU can't
 * show (Phase 21.4), against modelled devices: the HD Audio controller
 * matching and a Realtek ALC257 codec with its headphone jack, the audio
 * DSP's boot (NHLT, SOF firmware, IPC4) on a modelled DSP, and an I2C-HID
 * touchpad; then what the real DSP did at boot.  hwcheck mic [sleep]:
 * SofModelMicrophones, SofModelSleep */
static void report_hwcheck(Text *t, const char *a1, const char *a2)
{
    if (!strcmp(a1, "mic")) {                      /* the modelled DSP live, as a recording device */
        bool sleep = !strcmp(a2, "sleep");
        int failed = sleep ? SofModelSleep(say, t) : SofModelMicrophones(say, t);
        sayf(t, "hwcheck mic%s: %s, %d failed", sleep ? " sleep" : "", failed ? "done" : "all passed", failed);
        return;
    }
    int failed = HdaSelfCheck(say, t);
    int sfailed = SofSelfCheck(say, t);
    int ifailed = I2cHidSelfCheck(say, t);
    failed = failed < 0 || sfailed < 0 || ifailed < 0 ? -1 : failed + sfailed + ifailed;
    sayf(t, "     audio DSP on this machine: %s", SofStatus());
    sayf(t, "     GPIO controller on this machine: %s", GpioStatus());
    sayf(t, "hwcheck: %s, %d failed", failed ? "done" : "all passed", failed < 0 ? 1 : failed);
}

/* watchdog: which hardware watchdog an update's first start runs under;
 * watchdog test: start it and never reload it, so it resets the PC */
static void report_watchdog(Text *t, bool test)
{
    char d[128];
    WatchdogDescribe(d, sizeof(d));
    if (!d[0]) { say(t, "No hardware watchdog NovaOS can use on this PC."); return; }
    if (!test) { sayf(t, "Hardware watchdog: %s", d); return; }
    UmSaveAll();                                /* (the reset loses nothing) */
    if (!WatchdogStart(5)) { say(t, "No hardware watchdog NovaOS can use on this PC."); return; }
    sayf(t, "%s is running and is not reloaded: the PC resets in a few seconds.", d);
}

/* profile on [DELAY LENGTH] (ticks): the sampling profiler (ke/prof.c) */
static void profile_on(const char *a)
{
    UINT64 v[2] = { 0, 0 };
    for (int i = 0; i < 2; i++) {
        while (*a == ' ') a++;
        while (*a >= '0' && *a <= '9') v[i] = v[i] * 10 + (UINT64)(*a++ - '0');
    }
    ProfStart(v[0], v[1]);
}

/* @what: a report's name and its arguments, separated by single spaces.
 * One of NOVASYS_REPORT_*.  The hardware checks and the rest run under the
 * locks they have always run under, the desktop's and the big one. */
static unsigned report(Text *t, const char *what)
{
    static const struct { const char *name; bool admin; } known[] = {
        { "mem", false }, { "devices", false }, { "dmesg", false }, { "vol", false }, { "sync", false },
        { "watchdog", false }, { "hwcheck", false }, { "hwcheck mic", false }, { "hwcheck mic sleep", false },
        { "usbcheck", false }, { "profile", true }, { "watchdog test", true },
    };
    bool found = false, admin = true;
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
        if (!strcmp(what, known[i].name)) { found = true; admin = known[i].admin; }
    bool prof = !strncmp(what, "profile on", 10), trace = !strncmp(what, "trace ", 6) && what[6];
    if (!found && !prof && !trace) return NOVASYS_REPORT_UNKNOWN;
    if (admin && !um_caller_is_admin()) return NOVASYS_REPORT_DENIED;
    DesktopLock();
    bkl_acquire();
    if (!strcmp(what, "mem")) report_mem(t);
    else if (!strcmp(what, "devices")) report_devices(t);
    else if (!strcmp(what, "dmesg")) report_dmesg(t);
    else if (!strcmp(what, "usbcheck")) report_usbcheck(t);
    else if (!strncmp(what, "hwcheck", 7)) report_hwcheck(t, what[7] ? "mic" : "", !strcmp(what, "hwcheck mic sleep") ? "sleep" : "");
    else if (!strncmp(what, "watchdog", 8)) report_watchdog(t, what[8] != '\0');
    else if (!strcmp(what, "vol")) {
        char d[96];
        PersistDescribe(d, sizeof(d));
        say(t, " Volume in drive C is kept in memory and saved to:");
        say(t, d);
    } else if (!strcmp(what, "sync")) {
        UmSaveAll();
        say(t, PersistActive() ? "Drive C: and the registry are saved." : "There is no disk to save to.");
    } else if (prof) {
        profile_on(what + 10);
        say(t, "Profiling: \"profile\" shows where the time went.");
    } else if (!strcmp(what, "profile")) ProfReport(say, t);
    else {
        bool off = !strcmp(what + 6, "off");
        UmSetTrace(off ? NULL : what + 6);
        if (off) say(t, "System call tracing off.");
        else sayf(t, "Failing system calls of %s go to the serial port.", what + 6);
    }
    bkl_release();
    DesktopUnlock();
    return NOVASYS_REPORT_OK;
}

UINT64 UmSystemReport(UINT64 ptr)
{
    NovaSysReport q;
    if (!NT_SUCCESS(CopyFromUser(&q, (const void *)(uintptr_t)ptr, sizeof(q)))) return NOVASYS_REPORT_UNKNOWN;
    q.what[sizeof(q.what) - 1] = '\0';
    Text t = { NULL, 0, q.cap < TEXT_MAX ? q.cap : TEXT_MAX };
    t.buf = t.cap ? kmalloc(t.cap) : NULL;
    if (!t.buf) return NOVASYS_REPORT_UNKNOWN;
    unsigned r = report(&t, q.what);
    q.len = t.n;
    if (!NT_SUCCESS(CopyToUser((void *)(uintptr_t)q.text, t.buf, t.n)) ||
        !NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, &q, sizeof(q)))) r = NOVASYS_REPORT_UNKNOWN;
    kfree(t.buf);
    return r;
}
