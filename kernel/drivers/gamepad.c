/*
 * gamepad.c — game controllers that are not HID devices: the slots
 * programs read
 *
 * Each controller xpad.c finds gets a slot (gamepad.h) holding what it is
 * and its latest state; programs read them through CTL_GAMEPAD
 * (um_gui.c): xinput1_4.dll, and dinput8.dll and winmm.dll beside the HID
 * controllers, which those read themselves (userland/hidpad/).  A
 * controller gets an XInput user index (0-3) when it is plugged in: the
 * lowest one free, as Windows gives them.  Raw Input and hid.dll read its
 * HID side from the report ring here (um_hid.c's paths).
 */

#include "gamepad.h"
#include "../mm/vmm.h"
#include "../lib/string.h"
#include "../ke/printf.h"
#include "../ke/spinlock.h"
#include "../ke/waitq.h"
#include "../ke/scheduler.h"

/* ---------------------------------------------------------------------------
 * The slots
 * ------------------------------------------------------------------------- */

typedef struct {
    bool      used;
    PadInfo   info;
    PadState  st;
    PadRumble rumble;
    void     *ctx;
    UINT16    rl, rr;                 /* the motors as last set */
    PadRaw    last;                   /* its latest report */
} Pad;

static Pad        g_pads[PAD_SLOTS];
static KSpinLock  g_pad_lock = KSPINLOCK_INIT;
static UINT32     g_serial;
static PadRaw     g_raw[PAD_RAW_RING];
static UINT32     g_raw_seq;          /* the newest report's seq */
static UINT32     g_changes;          /* controllers plugged in or out */
static WaitQueue  g_rawq = WAITQ_INIT;
static PadRawSink g_sink;

/* The HID side Windows gives an Xbox controller (its Xbox driver's HID
 * collection, "IG_" in the device path): a game pad of X, Y (left stick),
 * Rx, Ry (right stick) and Z (left trigger up from 32768, right down),
 * 16 bits each, buttons 1-10 (A B X Y LB RB Back Start, the sticks) and
 * a hat (1-8 clockwise from up, 0 centred) */
static const UINT8 g_xbox_desc[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01,                   /* Generic Desktop, Game Pad, Application */
    0xA1, 0x00, 0x09, 0x30, 0x09, 0x31,                   /*   Physical: X, Y */
    0x15, 0x00, 0x27, 0xFF, 0xFF, 0x00, 0x00,             /*     0..65535 */
    0x95, 0x02, 0x75, 0x10, 0x81, 0x02, 0xC0,             /*     2 x 16 bits, Input (Data, Var, Abs) */
    0xA1, 0x00, 0x09, 0x33, 0x09, 0x34,                   /*   Physical: Rx, Ry */
    0x95, 0x02, 0x75, 0x10, 0x81, 0x02, 0xC0,
    0xA1, 0x00, 0x09, 0x32,                               /*   Physical: Z */
    0x95, 0x01, 0x75, 0x10, 0x81, 0x02, 0xC0,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x0A,                   /*   Buttons 1-10 */
    0x15, 0x00, 0x25, 0x01, 0x95, 0x0A, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x06, 0x81, 0x03,                               /*   6 bits padding */
    0x05, 0x01, 0x09, 0x39,                               /*   Hat switch: 1..8, 0..315 degrees, null state */
    0x15, 0x01, 0x25, 0x08, 0x35, 0x00, 0x46, 0x3B, 0x01, 0x65, 0x14,
    0x75, 0x04, 0x95, 0x01, 0x81, 0x42,
    0x15, 0x00, 0x25, 0x00, 0x35, 0x00, 0x45, 0x00, 0x65, 0x00,
    0x81, 0x03,                                           /*   4 bits padding */
    0xC0,
};
#define XBOX_REPORT_LEN 14

/* An Xbox controller's state as its HID report */
static void xbox_report(const PadState *st, UINT8 *r)
{
    const UINT16 ax[5] = { st->axis[PAD_X], st->axis[PAD_Y], st->axis[PAD_RX], st->axis[PAD_RY], st->axis[PAD_Z] };
    r[0] = 0;
    for (int i = 0; i < 5; i++) { r[1 + 2 * i] = (UINT8)ax[i]; r[2 + 2 * i] = (UINT8)(ax[i] >> 8); }
    r[11] = (UINT8)st->buttons;
    r[12] = (UINT8)((st->buttons >> 8) & 3);
    r[13] = st->pov < 0 ? 0 : (UINT8)(((st->pov + 2250) / 4500) % 8 + 1);
}

/* Into the ring (under g_pad_lock): @p's report @r of @len bytes */
static void raw_put(int slot, Pad *p, const UINT8 *r, int len)
{
    PadRaw *e = &p->last;
    memset(e, 0, sizeof(*e));
    e->seq = ++g_raw_seq;
    e->serial = p->info.serial;
    e->slot = (UINT8)slot;
    e->len = (UINT8)(len > PAD_REPORT_MAX ? PAD_REPORT_MAX : len);
    memcpy(e->data, r, e->len);
    g_raw[e->seq % PAD_RAW_RING] = *e;
}

int PadAttach(const PadInfo *info, PadRumble rumble, void *ctx)
{
    int slot = -1;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    for (int i = 0; i < PAD_SLOTS && slot < 0; i++) if (!g_pads[i].used) slot = i;
    if (slot >= 0) {
        Pad *p = &g_pads[slot];
        memset(p, 0, sizeof(*p));
        p->used = true;
        p->info = *info;
        p->info.serial = ++g_serial;
        p->info.xuser = -1;
        p->info.name[sizeof(p->info.name) - 1] = '\0';
        for (int u = 0; u < PAD_XINPUT_USERS && p->info.xuser < 0; u++) {
            bool taken = false;
            for (int i = 0; i < PAD_SLOTS; i++)
                if (i != slot && g_pads[i].used && g_pads[i].info.xuser == u) taken = true;
            if (!taken) p->info.xuser = (INT8)u;
        }
        p->st.pov = -1;
        for (int a = 0; a < PAD_AXES; a++) p->st.axis[a] = 32768;
        p->rumble = info->rumble ? rumble : NULL;
        p->ctx = ctx;
        g_changes++;
    }
    spin_unlock_irqrestore(&g_pad_lock, s);
    if (slot >= 0) waitq_wake(&g_rawq);
    return slot;
}

void PadReport(int slot, const PadState *st)
{
    if (slot < 0 || slot >= PAD_SLOTS) return;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    Pad *p = &g_pads[slot];
    UINT8 r[XBOX_REPORT_LEN];
    UINT32 serial = p->used ? p->info.serial : 0;
    if (serial) {
        UINT32 packet = p->st.packet;
        p->st = *st;
        p->st.packet = packet + 1;
        xbox_report(&p->st, r);
        raw_put(slot, p, r, sizeof(r));
    }
    PadRawSink sink = g_sink;
    spin_unlock_irqrestore(&g_pad_lock, s);
    if (serial) {
        waitq_wake(&g_rawq);
        if (sink) sink(slot, serial, r, sizeof(r));
    }
}

void PadDetach(int slot)
{
    if (slot < 0 || slot >= PAD_SLOTS) return;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    Pad *p = &g_pads[slot];
    UINT32 serial = p->used ? p->info.serial : 0;
    memset(p, 0, sizeof(*p));
    if (serial) g_changes++;
    PadRawSink sink = g_sink;
    spin_unlock_irqrestore(&g_pad_lock, s);
    if (serial) {
        waitq_wake(&g_rawq);
        if (sink) sink(slot, serial, NULL, -1);
    }
}

void PadRawInput(int slot, const void *data, int len)
{
    if ((slot != PAD_RAW_MOUSE && slot != PAD_RAW_KEYBOARD) || len <= 0 || len > PAD_REPORT_MAX) return;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    PadRaw *e = &g_raw[(g_raw_seq + 1) % PAD_RAW_RING];
    memset(e, 0, sizeof(*e));
    e->seq = ++g_raw_seq;
    e->serial = 1;
    e->slot = (UINT8)slot;
    e->len = (UINT8)len;
    memcpy(e->data, data, (size_t)len);
    spin_unlock_irqrestore(&g_pad_lock, s);
    waitq_wake(&g_rawq);
}

int PadGetDescriptor(int slot, UINT8 *out, int cap, UINT16 *in_len)
{
    if (slot < 0 || slot >= PAD_SLOTS) return 0;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    int n = g_pads[slot].used ? (int)sizeof(g_xbox_desc) : 0;
    if (n > cap) n = cap;
    if (n) memcpy(out, g_xbox_desc, (size_t)n);
    if (in_len) *in_len = XBOX_REPORT_LEN;
    spin_unlock_irqrestore(&g_pad_lock, s);
    return n;
}

int PadSlotOfSerial(UINT32 serial)
{
    int slot = -1;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    for (int i = 0; i < PAD_SLOTS && slot < 0; i++)
        if (serial && g_pads[i].used && g_pads[i].info.serial == serial) slot = i;
    spin_unlock_irqrestore(&g_pad_lock, s);
    return slot;
}

int PadReadRaw(UINT32 after, UINT32 known_changes, PadRaw *out, int max, UINT64 wait_ticks,
               UINT32 *newest, UINT32 *changes)
{
    UINT64 until = sched_ticks() + wait_ticks;
    for (;;) {
        UINT32 gen = waitq_gen(&g_rawq);
        int n = 0;
        IrqState s = spin_lock_irqsave(&g_pad_lock);
        if (after < g_raw_seq) {
            UINT32 first = g_raw_seq >= PAD_RAW_RING ? g_raw_seq - PAD_RAW_RING + 1 : 1;
            if (after + 1 > first) first = after + 1;
            for (UINT32 k = first; k <= g_raw_seq && n < max; k++) out[n++] = g_raw[k % PAD_RAW_RING];
        }
        UINT32 ch = g_changes;
        if (newest) *newest = g_raw_seq;
        if (changes) *changes = ch;
        spin_unlock_irqrestore(&g_pad_lock, s);
        UINT64 now = sched_ticks();
        if (n || !max || ch != known_changes || now >= until) return n;
        waitq_wait(&g_rawq, gen, until - now);
    }
}

bool PadLastRaw(int slot, UINT8 id, PadRaw *out)
{
    if (slot < 0 || slot >= PAD_SLOTS) return false;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    Pad *p = &g_pads[slot];
    bool ok = p->used && p->last.seq && p->last.data[0] == id;
    if (ok) *out = p->last;
    spin_unlock_irqrestore(&g_pad_lock, s);
    return ok;
}

void PadSetRawSink(PadRawSink fn) { g_sink = fn; }

UINT32 PadPresent(void)
{
    UINT32 m = 0;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    for (int i = 0; i < PAD_SLOTS; i++) if (g_pads[i].used) m |= 1u << i;
    spin_unlock_irqrestore(&g_pad_lock, s);
    return m;
}

bool PadGetInfo(int slot, PadInfo *out)
{
    if (slot < 0 || slot >= PAD_SLOTS) return false;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    bool ok = g_pads[slot].used;
    if (ok) *out = g_pads[slot].info;
    spin_unlock_irqrestore(&g_pad_lock, s);
    return ok;
}

bool PadGetState(int slot, PadState *out)
{
    if (slot < 0 || slot >= PAD_SLOTS) return false;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    bool ok = g_pads[slot].used;
    if (ok) *out = g_pads[slot].st;
    spin_unlock_irqrestore(&g_pad_lock, s);
    return ok;
}

int PadXInputSlot(int user)
{
    int slot = -1;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    for (int i = 0; i < PAD_SLOTS && slot < 0; i++)
        if (g_pads[i].used && g_pads[i].info.xuser == user && user >= 0) slot = i;
    spin_unlock_irqrestore(&g_pad_lock, s);
    return slot;
}

/* Programs set the motors as often as every frame: only a change goes to
 * the controller */
bool PadSetRumble(int slot, UINT16 left, UINT16 right)
{
    if (slot < 0 || slot >= PAD_SLOTS) return false;
    IrqState s = spin_lock_irqsave(&g_pad_lock);
    Pad *p = &g_pads[slot];
    PadRumble fn = p->used ? p->rumble : NULL;
    void *ctx = p->ctx;
    bool same = p->used && p->rl == left && p->rr == right;
    if (p->used) { p->rl = left; p->rr = right; }
    bool used = p->used;
    spin_unlock_irqrestore(&g_pad_lock, s);
    if (!used) return false;
    if (!fn || same) return true;
    return fn(ctx, left, right);
}
