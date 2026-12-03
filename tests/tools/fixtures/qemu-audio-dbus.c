/* QEMU D-Bus audio peer for the HD Audio regression fixtures. It supplies
 * looped stereo 48 kHz signed 16-bit PCM and optionally records playback. */
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <glib-unix.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define AUDIO_IFACE "org.qemu.Display1.Audio"
#define AUDIO_PATH "/org/qemu/Display1/Audio"
#define ARG(t) "<arg type='" t "' direction='in'/>"
#define INIT "<method name='Init'>" ARG("t") ARG("y") ARG("b") ARG("b") ARG("u") \
             ARG("y") ARG("u") ARG("u") ARG("b") "</method>"
#define COMMON INIT "<method name='Fini'>" ARG("t") "</method>" \
               "<method name='SetEnabled'>" ARG("t") ARG("b") "</method>" \
               "<method name='SetVolume'>" ARG("t") ARG("b") ARG("ay") "</method>"
static const char input_xml[] = "<node><interface name='" AUDIO_IFACE "InListener'>" COMMON
    "<method name='Read'>" ARG("t") ARG("t") "<arg type='ay' direction='out'/></method></interface></node>";
static const char output_xml[] = "<node><interface name='" AUDIO_IFACE "OutListener'>" COMMON
    "<method name='Write'>" ARG("t") ARG("ay") "</method></interface></node>";

typedef struct {
    const char *input;
    gsize input_size;
    gsize next;
    FILE *output;
    GMainLoop *loop;
    gboolean failed;
} Audio;

static void method(GDBusConnection *connection, const gchar *sender, const gchar *path,
                   const gchar *interface, const gchar *name, GVariant *values,
                   GDBusMethodInvocation *call, gpointer data)
{
    (void)connection; (void)sender; (void)path; (void)interface;
    Audio *audio = data;
    if (!strcmp(name, "Init")) {
        guint64 stream;
        guchar bits, channels;
        gboolean signed_pcm, floating, big_endian;
        guint frequency, frame_bytes, second_bytes;
        g_variant_get(values, "(tybbuyuub)", &stream, &bits, &signed_pcm, &floating,
                      &frequency, &channels, &frame_bytes, &second_bytes, &big_endian);
        if (bits != 16 || !signed_pcm || floating || frequency != 48000 || channels != 2 ||
            frame_bytes != 4 || big_endian) {
            fprintf(stderr, "QEMU audio stream %llu has unexpected PCM format (%u Hz, %u channels, %u bits)\n",
                    (unsigned long long)stream, frequency, channels, bits);
            goto fail;
        }
    } else if (!strcmp(name, "Read")) {
        guint64 stream, requested;
        g_variant_get(values, "(tt)", &stream, &requested);
        if (requested > 1u << 20 || requested % 4) goto fail;
        g_autofree char *buffer = g_malloc((gsize)requested);
        for (gsize offset = 0; offset < requested;) {
            gsize amount = MIN(requested - offset, audio->input_size - audio->next);
            memcpy(buffer + offset, audio->input + audio->next, amount);
            audio->next = (audio->next + amount) % audio->input_size;
            offset += amount;
        }
        GVariant *bytes = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, buffer, (gsize)requested, 1);
        g_dbus_method_invocation_return_value(call, g_variant_new("(@ay)", bytes));
        return;
    } else if (!strcmp(name, "Write") && audio->output) {
        g_autoptr(GVariant) bytes = g_variant_get_child_value(values, 1);
        gsize count;
        const void *pcm = g_variant_get_fixed_array(bytes, &count, 1);
        if (count % 4 || fwrite(pcm, 1, count, audio->output) != count || fflush(audio->output))
            goto fail;
    }
    g_dbus_method_invocation_return_value(call, NULL);
    return;
fail:
    audio->failed = TRUE;
    g_dbus_method_invocation_return_dbus_error(call, AUDIO_IFACE ".TestError", "Invalid audio transfer");
    g_main_loop_quit(audio->loop);
}

static const GDBusInterfaceVTable vtable = {.method_call = method};

static void peer_closed(GDBusConnection *connection, gboolean remote, GError *error, gpointer data)
{
    (void)connection; (void)remote; (void)error;
    g_main_loop_quit(data);
}

typedef struct {
    GVariant *reply;
    GError *error;
    gboolean done;
} Registration;

static void registered(GObject *bus, GAsyncResult *result, gpointer data)
{
    Registration *request = data;
    request->reply = g_dbus_connection_call_with_unix_fd_list_finish(G_DBUS_CONNECTION(bus),
        NULL, result, &request->error);
    request->done = TRUE;
}

static GDBusConnection *register_peer(GDBusConnection *bus, gboolean output, Audio *audio, GError **error)
{
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) < 0) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "could not create audio socket pair");
        return NULL;
    }
    g_autoptr(GUnixFDList) fds = g_unix_fd_list_new_from_array(pair + 1, 1);
    g_autoptr(GSocket) socket = g_socket_new_from_fd(pair[0], error);
    if (!socket) {
        close(pair[0]);
        return NULL;
    }
    const char *registration = output ? "RegisterOutListener" : "RegisterInListener";
    g_autoptr(GVariant) result = NULL;
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        /* Dispatch the first peer while the second one is being registered. */
        Registration request = {0};
        g_dbus_connection_call_with_unix_fd_list(bus, "org.qemu", AUDIO_PATH,
            AUDIO_IFACE, registration, g_variant_new("(h)", 0), NULL,
            G_DBUS_CALL_FLAGS_NO_AUTO_START, 2000, fds, NULL, registered, &request);
        while (!request.done) g_main_context_iteration(NULL, TRUE);
        result = request.reply;
        if (result) break;
        *error = request.error;
        if (!g_error_matches(*error, G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER) &&
            !g_error_matches(*error, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN) &&
            !g_error_matches(*error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD))
            return NULL;
        if (attempt == 99) return NULL;
        g_clear_error(error);
        g_usleep(100000);
    }
    g_autoptr(GSocketConnection) stream = g_socket_connection_factory_create_connection(socket);
    g_autoptr(GDBusConnection) peer = g_dbus_connection_new_sync(G_IO_STREAM(stream), NULL,
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_DELAY_MESSAGE_PROCESSING,
        NULL, NULL, error);
    if (!peer) return NULL;
    g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(output ? output_xml : input_xml, error);
    const char *path = output ? AUDIO_PATH "OutListener" : AUDIO_PATH "InListener";
    if (!node || !g_dbus_connection_register_object(peer, path, node->interfaces[0], &vtable, audio, NULL, error))
        return NULL;
    g_signal_connect(peer, "closed", G_CALLBACK(peer_closed), audio->loop);
    g_dbus_connection_start_message_processing(peer);
    return g_steal_pointer(&peer);
}

static gboolean stop(gpointer data)
{
    g_main_loop_quit(data);
    return G_SOURCE_REMOVE;
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    g_autoptr(GError) error = NULL;
    g_autofree char *input = NULL;
    g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
    Audio audio = {.loop = loop};
    if (!g_file_get_contents(argv[1], &input, &audio.input_size, &error) ||
        !audio.input_size || audio.input_size % 4) {
        fprintf(stderr, "invalid input PCM: %s\n", error ? error->message : "incomplete frames");
        return 2;
    }
    audio.input = input;
    if (strcmp(argv[2], "-") && !(audio.output = fopen(argv[2], "wb"))) {
        perror(argv[2]);
        return 2;
    }
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    g_autoptr(GDBusConnection) output = audio.output && bus ? register_peer(bus, TRUE, &audio, &error) : NULL;
    g_autoptr(GDBusConnection) record = bus && !error ? register_peer(bus, FALSE, &audio, &error) : NULL;
    if (record && !audio.failed) {
        g_unix_signal_add(SIGTERM, stop, loop);
        puts("ready");
        fflush(stdout);
        g_main_loop_run(loop);
    } else {
        fprintf(stderr, "QEMU audio setup: %s\n", error ? error->message : "unavailable");
        audio.failed = TRUE;
    }
    if (audio.output && fclose(audio.output)) audio.failed = TRUE;
    return audio.failed ? 1 : 0;
}
