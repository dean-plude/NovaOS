/* One RGB frame from a test-owned local SPICE GL display channel. */
#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurface.h>
#include <stdbool.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

/* UTM ships the dynamic libraries without public headers. The symbols
 * below use the GLib and SPICE public C ABI from CocoaSpice's headers. */
typedef struct Session Session;
typedef struct Channel Channel;
typedef struct MainLoop MainLoop;
typedef void (*Callback)(void);
typedef struct {
    int fd;
    uint32_t width, height, stride, fourcc;
    int y0top;
} Scanout;

extern Session *spice_session_new(void);
extern int spice_session_connect(Session *);
extern void spice_session_disconnect(Session *);
extern int spice_channel_connect(Channel *);
extern const Scanout *spice_display_channel_get_gl_scanout(Channel *);
extern void spice_display_channel_gl_draw_done(Channel *);
extern void g_object_get(void *, const char *, ...);
extern void g_object_set(void *, const char *, ...);
extern void g_object_unref(void *);
extern unsigned long g_signal_connect_data(void *, const char *, Callback, void *, void *, unsigned);
extern MainLoop *g_main_loop_new(void *, int);
extern void g_main_loop_run(MainLoop *);
extern void g_main_loop_quit(MainLoop *);
extern void g_main_loop_unref(MainLoop *);
extern unsigned g_timeout_add_seconds(unsigned, int (*)(void *), void *);
extern int g_source_remove(unsigned);

#define FOURCC(a, b, c, d) ((uint32_t)(a)<<24 | (uint32_t)(b)<<16 | (uint32_t)(c)<<8 | (uint32_t)(d))

typedef struct {
    MainLoop *loop;
    IOSurfaceRef surface;
    IOSurfaceID surface_id;
    uint32_t width, height;
    bool top_down, saved, timed_out, sample;
    uint32_t sample_x, sample_y;
    uint32_t min_color_pixels;
    uint8_t sample_rgb[3];
    unsigned scanouts, draws, writer_step;
    bool writer_sequence, ring3_sequence, desktop, desktop_lock, desktop_saved;
    uint8_t *rgb;
    size_t rgb_bytes;
    const char *out;
} Capture;

static void acquire_scanout(Channel *channel, Capture *capture)
{
    const Scanout *scanout = spice_display_channel_get_gl_scanout(channel);
    if (!scanout || scanout->fd < 0 || scanout->width != capture->width || scanout->height != capture->height)
        return;
    if (!capture->surface_id) {
        struct pollfd fd = { .fd = scanout->fd, .events = POLLIN };
        IOSurfaceID id = 0;
        if (poll(&fd, 1, 0) != 1 || !(fd.revents & POLLIN) ||
            fd.revents & (POLLHUP | POLLERR | POLLNVAL) || read(fd.fd, &id, sizeof(id)) != sizeof(id))
            return;
        capture->surface_id = id;
    }
    capture->surface = IOSurfaceLookup(capture->surface_id);
    capture->top_down = scanout->y0top != 0;
}

static void scanout_changed(Channel *channel, void *spec, Capture *capture)
{
    (void)spec;
    if (capture->surface) CFRelease(capture->surface);
    capture->surface = NULL;
    capture->surface_id = 0;
    const Scanout *scanout = spice_display_channel_get_gl_scanout(channel);
    if (!scanout || scanout->fd < 0) return;
    capture->scanouts++;
    fprintf(stderr, "GL primary scanout %ux%u stride %u fourcc %08x y0top %d\n",
            scanout->width, scanout->height, scanout->stride, scanout->fourcc, scanout->y0top);
    acquire_scanout(channel, capture);
}

static size_t copy_nonblack(Capture *capture)
{
    IOSurfaceRef surface = capture->surface;
    if (!surface || IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) != 0) return 0;

    size_t nonblack = 0;
    uint32_t format = IOSurfaceGetPixelFormat(surface);
    bool rgba = format == FOURCC('R','G','B','A');
    bool bgra = format == FOURCC('B','G','R','A');
    size_t pitch = IOSurfaceGetBytesPerRow(surface), width = capture->width, height = capture->height;
    const uint8_t *base = IOSurfaceGetBaseAddress(surface);
    if (base && (rgba || bgra) && IOSurfaceGetPlaneCount(surface) <= 1 &&
        IOSurfaceGetBytesPerElement(surface) == 4 && IOSurfaceGetWidth(surface) == width &&
        IOSurfaceGetHeight(surface) == height && pitch >= width * 4 &&
        pitch <= IOSurfaceGetAllocSize(surface) / height) {
        for (size_t y = 0; y < height; y++) {
            const uint8_t *line = base + (capture->top_down ? y : height - 1 - y) * pitch;
            uint8_t *rgb = capture->rgb + y * width * 3;
            for (size_t x = 0; x < width; x++, line += 4, rgb += 3) {
                rgb[0] = line[rgba ? 0 : 2];
                rgb[1] = line[1];
                rgb[2] = line[rgba ? 2 : 0];
                nonblack += (rgb[0] | rgb[1] | rgb[2]) != 0;
            }
        }
    } else if (capture->draws <= 3) {
        fprintf(stderr, "Unsupported IOSurface format %08x, pitch %zu, %zux%zu %zu planes\n",
                format, pitch, IOSurfaceGetWidth(surface), IOSurfaceGetHeight(surface),
                IOSurfaceGetPlaneCount(surface));
    }
    if (IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) != 0) return 0;
    return nonblack;
}

static bool write_frame(const Capture *capture, const char *path)
{
    FILE *file = fopen(path, "wbx");
    if (!file) { perror("output"); return false; }
    bool ok = fprintf(file, "P6\n%u %u\n255\n", capture->width, capture->height) > 0 &&
        fwrite(capture->rgb, 1, capture->rgb_bytes, file) == capture->rgb_bytes;
    if (fclose(file) != 0) ok = false;
    if (!ok) unlink(path);
    return ok;
}

static const struct {
    const char *phase;
    uint8_t color[3];
    uint32_t pixels;
} writer_frames[] = {
    { "legacy", {255, 0, 0}, 8000 },
    { "direct", {255, 0, 255}, 32000 },
    { "software", {0, 255, 255}, 32000 },
    { "ring3", {17, 201, 113}, 32000 },
    { "locked", {0, 90, 158}, 0 },
};

static bool has_color(const Capture *capture, const uint8_t color[3], uint32_t minimum)
{
    for (size_t offset = 0; offset < capture->rgb_bytes; offset += 3)
        if (!memcmp(capture->rgb + offset, color, 3) && --minimum == 0) return true;
    return false;
}

static void save_writer_frame(Capture *capture)
{
    unsigned step = capture->writer_step;
    const uint8_t *color = writer_frames[step].color;
    uint32_t minimum = writer_frames[step].pixels;
    if (minimum) {
        if (!has_color(capture, color, minimum)) return;
    } else {
        /* Solid stock avatar beside the initial, inside the Win+L panel. */
        size_t sample = ((size_t)490 * capture->width + 991) * 3;
        if (memcmp(capture->rgb + sample, color, 3)) return;
    }
    char path[PATH_MAX];
    int bytes = snprintf(path, sizeof(path), "%s/%s.ppm", capture->out, writer_frames[step].phase);
    if (bytes < 0 || (size_t)bytes >= sizeof(path) || !write_frame(capture, path)) {
        g_main_loop_quit(capture->loop);
        return;
    }
    fprintf(stderr, "Saved phase %s\n", writer_frames[step].phase);
    unsigned frames = capture->ring3_sequence ? 5 : 3;
    if (++capture->writer_step == frames) {
        capture->saved = true;
        g_main_loop_quit(capture->loop);
    }
}

static void save_desktop_lock_frame(Capture *capture, size_t nonblack)
{
    const char *name = "primary-gl.ppm";
    if (!capture->desktop_saved) {
        if (nonblack < (size_t)capture->width * capture->height / 2) return;
    } else {
        static const uint8_t accent[] = {0, 90, 158};
        size_t offset = ((size_t)490 * capture->width + 991) * 3;
        if (memcmp(capture->rgb + offset, accent, sizeof(accent))) return;
        name = "locked.ppm";
    }
    char path[PATH_MAX];
    int length = snprintf(path, sizeof(path), "%s/%s", capture->out, name);
    if (length < 0 || (size_t)length >= sizeof(path) || !write_frame(capture, path)) {
        g_main_loop_quit(capture->loop);
        return;
    }
    if (capture->desktop_saved) {
        capture->saved = true;
        g_main_loop_quit(capture->loop);
    } else {
        capture->desktop_saved = true;
        fprintf(stderr, "Saved full desktop\n");
    }
}

static void draw(Channel *channel, uint32_t x, uint32_t y, uint32_t w, uint32_t h, Capture *capture)
{
    (void)x; (void)y; (void)w; (void)h;
    capture->draws++;
    if (!capture->surface) acquire_scanout(channel, capture);
    size_t nonblack = !capture->saved ? copy_nonblack(capture) : 0;

    /* Acknowledge the producer after unlocking and copying the IOSurface.
     * Parsing failures or a black frame must also release the draw. */
    spice_display_channel_gl_draw_done(channel);
    if (nonblack <= 1024) return;
    if (capture->desktop_lock) {
        save_desktop_lock_frame(capture, nonblack);
        return;
    }
    if (capture->desktop && nonblack < (size_t)capture->width * capture->height / 2) return;
    if (capture->writer_sequence) {
        if (!capture->saved) save_writer_frame(capture);
        return;
    }
    if (capture->sample) {
        size_t offset = ((size_t)capture->sample_y * capture->width + capture->sample_x) * 3;
        if (memcmp(capture->rgb + offset, capture->sample_rgb, sizeof(capture->sample_rgb))) return;
    }
    if (capture->min_color_pixels && !has_color(capture, capture->sample_rgb, capture->min_color_pixels)) return;
    capture->saved = write_frame(capture, capture->out);
    if (capture->saved)
        fprintf(stderr, "Saved primary GL frame with %zu nonblack pixels\n", nonblack);
    g_main_loop_quit(capture->loop);
}

static void channel_opened(Session *session, Channel *channel, Capture *capture)
{
    (void)session;
    int type = -1, id = -1;
    g_object_get(channel, "channel-type", &type, "channel-id", &id, NULL);
    fprintf(stderr, "SPICE channel type %d id %d\n", type, id);
    if (type != 2 || id != 0) return; /* SPICE DISPLAY, primary only */
    g_signal_connect_data(channel, "notify::gl-scanout", (Callback)scanout_changed, capture, NULL, 0);
    g_signal_connect_data(channel, "gl-draw", (Callback)draw, capture, NULL, 0);
    spice_channel_connect(channel);
}

static int timeout(void *arg)
{
    Capture *capture = arg;
    capture->timed_out = true;
    g_main_loop_quit(capture->loop);
    return 0;
}

static uint32_t dimension(const char *str)
{
    char *end;
    unsigned long value = strtoul(str, &end, 10);
    return value && value <= 4096 && !*end ? (uint32_t)value : 0;
}

static bool parse_bounded(char **arguments, unsigned count, const uint32_t *max, uint32_t *value)
{
    for (unsigned i = 0; i < count; ++i) {
        char *end;
        unsigned long n = strtoul(arguments[i], &end, 10);
        if (end == arguments[i] || *end || n > max[i]) return false;
        value[i] = (uint32_t)n;
    }
    return true;
}

static bool parse_sample(Capture *capture, char **arguments)
{
    const uint32_t max[] = {capture->width - 1, capture->height - 1, 255, 255, 255};
    uint32_t value[5];
    if (!parse_bounded(arguments, 5, max, value)) return false;
    capture->sample = true;
    capture->sample_x = value[0];
    capture->sample_y = value[1];
    for (unsigned i = 0; i < 3; ++i) capture->sample_rgb[i] = (uint8_t)value[i + 2];
    return true;
}

static bool parse_color(Capture *capture, char **arguments)
{
    const uint32_t max[] = {255, 255, 255, capture->width * capture->height};
    uint32_t value[4];
    if (!parse_bounded(arguments, 4, max, value) || !value[3]) return false;
    for (unsigned i = 0; i < 3; ++i) capture->sample_rgb[i] = (uint8_t)value[i];
    capture->min_color_pixels = value[3];
    return true;
}

int main(int argc, char **argv)
{
    struct stat socket_info;
    if ((argc != 5 && argc != 6 && argc != 10 && argc != 11) || argv[1][0] != '/' || lstat(argv[1], &socket_info) ||
        !S_ISSOCK(socket_info.st_mode) || socket_info.st_uid != getuid()) {
        fprintf(stderr, "Usage: %s OWNED_UNIX_SOCKET WIDTH HEIGHT NEW.ppm "
                        "[--desktop | --desktop-lock | --pixel X Y R G B | --color R G B COUNT | --writer-sequence | --writer-scene-sequence | --writer-native-sequence]\n",
                        argv[0]);
        return 2;
    }
    Capture capture = { .width = dimension(argv[2]), .height = dimension(argv[3]), .out = argv[4] };
    if (!capture.width || !capture.height) return 2;
    if (argc == 6) {
        capture.desktop = strcmp(argv[5], "--desktop") == 0;
        capture.desktop_lock = strcmp(argv[5], "--desktop-lock") == 0;
        capture.ring3_sequence = strcmp(argv[5], "--writer-scene-sequence") == 0;
        bool native_writer = strcmp(argv[5], "--writer-native-sequence") == 0;
        if ((capture.ring3_sequence || native_writer || capture.desktop_lock) &&
            (capture.width != 1920 || capture.height != 1080)) return 2;
        capture.writer_sequence = capture.ring3_sequence || native_writer || strcmp(argv[5], "--writer-sequence") == 0;
        if (native_writer) capture.writer_step = 1;
        if (!capture.desktop && !capture.desktop_lock && !capture.writer_sequence) return 2;
    }
    if (argc == 10 && (strcmp(argv[5], "--color") || !parse_color(&capture, argv + 6))) return 2;
    if (argc == 11 && (strcmp(argv[5], "--pixel") || !parse_sample(&capture, argv + 6))) return 2;
    capture.rgb_bytes = (size_t)capture.width * capture.height * 3;
    capture.rgb = malloc(capture.rgb_bytes);
    if (!capture.rgb) return 1;
    capture.loop = g_main_loop_new(NULL, 0);
    Session *session = spice_session_new();
    g_object_set(session, "unix-path", argv[1], NULL);
    g_signal_connect_data(session, "channel-new", (Callback)channel_opened, &capture, NULL, 0);
    if (spice_session_connect(session)) {
        unsigned timer = g_timeout_add_seconds(capture.ring3_sequence ? 240 : capture.writer_sequence ? 150 :
                                               capture.desktop_lock ? 70 : 45,
                                               timeout, &capture);
        g_main_loop_run(capture.loop);
        if (!capture.timed_out) g_source_remove(timer);
        spice_session_disconnect(session);
    }
    if (!capture.saved) {
        fprintf(stderr, "No complete primary capture in %u scanouts, %u draws, %u saved phases\n",
                capture.scanouts, capture.draws, capture.writer_step);
        if (capture.desktop_saved) {
            char path[PATH_MAX];
            int length = snprintf(path, sizeof(path), "%s/last-frame.ppm", capture.out);
            if (length > 0 && (size_t)length < sizeof(path)) write_frame(&capture, path);
        }
    }
    if (capture.surface) CFRelease(capture.surface);
    g_object_unref(session);
    g_main_loop_unref(capture.loop);
    free(capture.rgb);
    return !capture.saved;
}
