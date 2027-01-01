/* The host of console.c's console: what userland/novacon/host.c does between
 * the kernel and screen.c and keys.c, without its thread */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../../userland/novacon/con.h"

typedef struct {
    uint32_t (*next)(void *, uint32_t, uint32_t *), (*answer)(void *, uint32_t), (*mode)(void);
    _Bool (*rubout)(void);
    int (*key)(const void *, int);
} Kernel;

static const Kernel *k;
static ConHost h;
static char ask[sizeof(NovaConAsk) + 64 * 1024], out[1024 * 1024], given[1024 * 1024];
static size_t out_n;

void ConPut(ConHost *c, const char *data, int len)
{
    (void)c;
    assert(out_n + (size_t)len < sizeof(out));
    memcpy(out + out_n, data, (size_t)len);
    out_n += (size_t)len;
}
uint32_t ConInputMode(ConHost *c) { (void)c; return k->mode(); }
bool ConRubout(ConHost *c) { (void)c; return k->rubout(); }
void ConKey(ConHost *c, uint16_t vk, uint16_t ch, uint32_t ctrl)
{
    (void)c;
    for (int down = 1; down >= 0; down--) {
        NovaConKey r = { .type = 1, .down = down, .repeat = 1, .vk = vk, .ch = ch, .ctrl = ctrl };
        assert(k->key(&r, 1) == 1);
    }
}

void host_start(const Kernel *kernel, int cols, int rows, bool crlf)
{
    memset(&h, 0, sizeof(h));
    k = kernel;
    h.cols = (uint16_t)cols;
    h.rows = (uint16_t)rows;
    h.crlf = crlf;
    assert(ConScreensNew(&h));
}

bool host_turn(void)
{
    uint32_t need, result;
    assert(!k->next(ask, sizeof(ask), &need) && need <= sizeof(ask));
    NovaConAsk a;
    memcpy(&a, ask, sizeof(a));
    char *data = ask + sizeof(a);
    if (a.op == CON_ASK_NONE || a.op == CON_ASK_END) return false;
    h.out_mode = a.out_mode;
    if (a.op == CON_ASK_TEXT) ConScreenText(&h, a.screen, data, (int)a.len);
    else if (a.op == CON_ASK_CLOSED) ConScreenClosed(&h, a.screen);
    else {
        uint32_t status = ConScreenCall(&h, a.screen, a.op, a.value, data, a.len, &result);
        NovaConAnswer r = { a.seq, status, result };
        memcpy(data - sizeof(r), &r, sizeof(r));
        assert(!k->answer(data - sizeof(r), (uint32_t)sizeof(r) + a.len));
    }
    return true;
}

void host_resize(int cols, int rows)
{
    h.cols = (uint16_t)cols;
    h.rows = (uint16_t)rows;
    ConScreenResized(&h, true);
}

void host_keys(const char *s) { ConKeys(&h, s, (int)strlen(s)); }

const char *host_output(void)
{
    memcpy(given, out, out_n);
    given[out_n] = 0;
    out_n = 0;
    return given;
}

int host_screens(void)
{
    int n = 0;
    for (int i = 0; i < CON_SCREENS; i++) n += h.screen[i].cells != NULL;
    return n;
}

void host_stop(void) { ConScreensFree(&h); }
