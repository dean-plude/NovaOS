#ifndef NOVARUN_CONSOLE_H
#define NOVARUN_CONSOLE_H

/* Private opt-in test framing carried in the same ConPTY stream as output.
 * The OSC is ignored by regular VT rendering. The token scopes one boot's
 * serial capture to the cmd instance opened by the runner. */
#define NOVARUN_OSC "\x1b]777;novarun;"
#define NOVARUN_TOKEN_LENGTH 16
#define NOVARUN_READY "ready;"
#define NOVARUN_REPAINT_BEGIN "repaint;begin"
#define NOVARUN_REPAINT_END "repaint;end"

static int NovaRunTokenValid(const char *token)
{
    for (unsigned i = 0; i < NOVARUN_TOKEN_LENGTH; ++i) {
        char ch = token[i];
        if (!(ch >= '0' && ch <= '9') && !(ch >= 'a' && ch <= 'f')) return 0;
    }
    return 1;
}

#endif
