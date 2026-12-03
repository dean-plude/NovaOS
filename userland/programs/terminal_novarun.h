#ifndef TERMINAL_NOVARUN_H
#define TERMINAL_NOVARUN_H

#include "../../include/nova_novarun_console.h"

static char capture_token[NOVARUN_TOKEN_LENGTH + 1];
static char capture_osc[sizeof(NOVARUN_OSC) + NOVARUN_TOKEN_LENGTH + 20];
static size_t capture_osc_size;
static unsigned char capture_output[100];
static size_t capture_output_size;
static bool capture_active, capture_repainting;

static void capture_flush(void)
{
    if (!capture_output_size) return;
    const char digits[] = "0123456789abcdef";
    char message[sizeof("NOVARUN-DATA ") + NOVARUN_TOKEN_LENGTH + 1 + 2 * sizeof(capture_output)];
    int start = snprintf(message, sizeof(message), "NOVARUN-DATA %s ", capture_token);
    for (size_t i = 0; i < capture_output_size; ++i) {
        message[start + 2 * i] = digits[capture_output[i] >> 4];
        message[start + 2 * i + 1] = digits[capture_output[i] & 15];
    }
    message[start + 2 * capture_output_size] = 0;
    OutputDebugStringA(message);
    capture_output_size = 0;
}

static void capture_byte(char ch)
{
    if (!capture_active || capture_repainting) return;
    capture_output[capture_output_size++] = (unsigned char)ch;
    if (capture_output_size == sizeof(capture_output)) capture_flush();
}

static bool capture_marker(void)
{
    char message[64];
    char *frame = capture_osc + sizeof(NOVARUN_OSC) - 1;
    capture_osc[capture_osc_size - 1] = 0;             /* BEL */
    size_t ready_length = sizeof(NOVARUN_READY) - 1;
    if (!strncmp(frame, NOVARUN_READY, ready_length) &&
        strlen(frame + ready_length) == NOVARUN_TOKEN_LENGTH && NovaRunTokenValid(frame + ready_length)) {
        capture_flush();
        capture_active = false;
        capture_repainting = false;
        memcpy(capture_token, frame + ready_length, sizeof(capture_token));
        snprintf(message, sizeof(message), "NOVARUN-READY %s", capture_token);
        OutputDebugStringA(message);
        return true;
    }
    if (!capture_token[0]) return false;
    if (!strcmp(frame, NOVARUN_REPAINT_BEGIN) || !strcmp(frame, NOVARUN_REPAINT_END)) {
        capture_repainting = !strcmp(frame, NOVARUN_REPAINT_BEGIN);
        return true;
    }
    if (!strncmp(frame, "start;", 6) && !strcmp(frame + 6, capture_token)) {
        capture_repainting = false;
        capture_active = true;
        return true;
    }
    if (!capture_active || strncmp(frame, "done;", 5) ||
        strncmp(frame + 5, capture_token, NOVARUN_TOKEN_LENGTH) ||
        frame[5 + NOVARUN_TOKEN_LENGTH] != ';') return false;
    const char *status = frame + 6 + NOVARUN_TOKEN_LENGTH;
    size_t length = strspn(status, "0123456789");
    if (!length || length > 10 || status[length]) return false;
    capture_flush();
    capture_active = false;
    capture_repainting = false;
    snprintf(message, sizeof(message), "NOVARUN-DONE %s %s", capture_token, status);
    OutputDebugStringA(message);
    return true;
}

/* Preserve the ordering of output and completion, including markers split
 * across reads. The original, unmodified bytes also go to the VT renderer. */
static void capture_conpty(const char *data, size_t bytes)
{
    const char prefix[] = NOVARUN_OSC;
    for (size_t i = 0; i < bytes; ++i) {
        char ch = data[i];
        if (!capture_osc_size && ch != '\x1b') {
            capture_byte(ch);
            continue;
        }
        bool prefix_mismatch = capture_osc_size < sizeof(prefix) - 1 &&
                               ch != prefix[capture_osc_size];
        if (prefix_mismatch || (capture_osc_size && ch == '\x1b') || capture_osc_size == sizeof(capture_osc)) {
            for (size_t j = 0; j < capture_osc_size; ++j) capture_byte(capture_osc[j]);
            capture_osc_size = 0;
            if (ch != '\x1b') {
                capture_byte(ch);
                continue;
            }
        }
        capture_osc[capture_osc_size++] = ch;
        if (ch == '\a' && capture_osc_size >= sizeof(prefix)) {
            if (!capture_marker()) {
                capture_osc[capture_osc_size - 1] = '\a';
                for (size_t j = 0; j < capture_osc_size; ++j) capture_byte(capture_osc[j]);
            }
            capture_osc_size = 0;
        }
    }
    capture_flush();
}

#endif
