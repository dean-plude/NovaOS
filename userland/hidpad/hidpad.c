/*
 * hidpad.c — HID game pads and joysticks (novahidpad.h)
 *
 * A game pad or joystick (an application collection of Generic Desktop
 * usage 4 or 5) that is not an Xbox controller is a collection of the HID
 * class driver, with no driver of its own on it, as on Windows.  Its
 * preparsed data says where the buttons (Button page usages 1-32), the
 * axes (Generic Desktop X, Y, Z, Rx, Ry, Rz, Slider, Dial) and the hat
 * switch are in its reports, and each report becomes the state DirectInput
 * shows: axes from 0 to 65535 over their logical range, the hat in
 * hundredths of a degree.  A D-pad given as Generic Desktop D-pad Up, Down,
 * Right and Left buttons (usages 0x90-0x93) becomes the hat too.
 *
 * One read is always waiting at each controller; the reports that came
 * since are taken when somebody asks for its state, so there is no thread.
 * The class driver keeps the newest 32, and each says all there is to know.
 */
#include <windows.h>
#include <string.h>
#include <hidsdi.h>
#include <novahidp.h>
#include <novahidpad.h>
#include <novapnp.h>

#define PAGE_DESKTOP 0x01
#define PAGE_BUTTON  0x09
#define HAT          0x39
#define DPAD         0x90                   /* Up, Down, Right, Left */
#define LOOK_MS      250                    /* how often the device tree is asked for news */

/* The waiting read: not in this DLL's own memory, which the kernel would
 * write a report into after a program unloaded it */
typedef struct { OVERLAPPED io; BYTE r[1]; } Wait;

typedef struct {
    DWORD        node;                      /* its collection's device node (0: a free entry) */
    HANDLE       h;                         /* NULL: unplugged */
    NovaPadInfo  info;
    NovaPadState st;
    const NovaHidP *pp;
    Wait        *wait;
} Pad;

static SRWLOCK g_lock = SRWLOCK_INIT;
static Pad     g_pad[HIDPAD_MAX];
static DWORD   g_seen, g_looked;            /* the newest device event known, and when that was asked */
static BOOL    g_scanned, g_again;          /* (a controller was not ready yet) */

/* ---- reports ---- */

static LONG field(const BYTE *r, UINT len, UINT bit, UINT size, BOOL sign)
{
    DWORD v = 0;
    for (UINT k = 0; k < size && k < 32 && (bit + k) / 8 < len; k++)
        if (r[(bit + k) / 8] & (1u << ((bit + k) % 8))) v |= 1u << k;
    if (sign && size && size < 32 && (v & (1u << (size - 1)))) v |= ~0u << size;
    return (LONG)v;
}

static LONG dpad_angle(BOOL up, BOOL down, BOOL right, BOOL left)
{
    if (up && down) up = down = FALSE;
    if (left && right) left = right = FALSE;
    if (up)    return right ? 4500 : left ? 31500 : 0;
    if (down)  return right ? 13500 : left ? 22500 : 18000;
    return right ? 9000 : left ? 27000 : -1;
}

/* The usage of field @k of @c */
static WORD usage_of(const NovaHidCap *c, UINT k)
{
    return c->umin + k > c->umax ? c->umax : (WORD)(c->umin + k);
}

/* The parts of a controller @c describes: input fields with a usage each */
static BOOL wanted(const NovaHidCap *c)
{
    return c->rtype == 0 && !c->array && !c->constant && (c->page == PAGE_BUTTON || c->page == PAGE_DESKTOP);
}

/* Report @r (its ID byte first) into @p's state */
static void decode(Pad *p, const BYTE *r, UINT len)
{
    NovaPadState st = p->st;
    BOOL dir[4] = { 0 }, dpad = FALSE, hat = FALSE;
    for (int i = 0; i < p->pp->ncaps; i++) {
        const NovaHidCap *c = &p->pp->caps[i];
        if (!wanted(c) || c->id != r[0]) continue;
        for (UINT k = 0; k < c->count; k++) {
            WORD u = usage_of(c, k);
            LONG v = field(r + 1, len - 1, c->bit + k * c->size, c->size, c->lmin < 0);
            if (c->page == PAGE_BUTTON) {
                if (u < 1 || u > 32) continue;
                if (v) st.buttons |= 1u << (u - 1);
                else st.buttons &= ~(1u << (u - 1));
            } else if (u >= 0x30 && u <= 0x37) {
                LONGLONG lo = c->lmin, hi = c->lmax, at = v < lo ? lo : v > hi ? hi : v;
                if (hi > lo) st.axis[u - 0x30] = (WORD)((at - lo) * 65535 / (hi - lo));
            } else if (u == HAT) {
                LONG n = c->lmax - c->lmin + 1;
                st.pov = n > 0 && v >= c->lmin && v <= c->lmax ? (LONG)((LONGLONG)(v - c->lmin) * 36000 / n) : -1;
                hat = TRUE;
            } else if (u >= DPAD && u < DPAD + 4) {
                dir[u - DPAD] = v != 0;
                dpad = TRUE;
            }
        }
    }
    if (dpad && !hat) st.pov = dpad_angle(dir[0], dir[1], dir[2], dir[3]);
    if (!memcmp(&st, &p->st, sizeof(st))) return;
    st.packet++;
    p->st = st;
}

/* ---- the controllers (under g_lock) ---- */

/* No read is waiting: the last one failed */
static void unplugged(Pad *p)
{
    CloseHandle(p->h);
    CloseHandle(p->wait->io.hEvent);
    HeapFree(GetProcessHeap(), 0, p->wait);
    HidD_FreePreparsedData((PHIDP_PREPARSED_DATA)p->pp);
    p->h = NULL;
    p->pp = NULL;
    p->wait = NULL;
}

static void next_report(Pad *p)
{
    ResetEvent(p->wait->io.hEvent);
    if (!ReadFile(p->h, p->wait->r, p->pp->rlen[0], NULL, &p->wait->io) && GetLastError() != ERROR_IO_PENDING) unplugged(p);
}

/* The reports that came since; then a read is left waiting for the next */
static void take_reports(Pad *p)
{
    UINT len = p->pp->rlen[0];
    for (int n = 0; p->h && n < 64; n++) {
        DWORD got = 0;
        if (!HasOverlappedIoCompleted(&p->wait->io)) return;
        if (GetOverlappedResult(p->h, &p->wait->io, &got, FALSE)) {
            if (got >= 2) decode(p, p->wait->r, got < len ? got : len);
        } else if (GetLastError() != ERROR_OPERATION_ABORTED) {    /* (a read goes with the thread that began it) */
            unplugged(p);
            return;
        }
        next_report(p);
    }
}

/* What @p's controller has, from its preparsed data */
static void facts(Pad *p)
{
    NovaPadInfo *i = &p->info;
    for (int k = 0; k < p->pp->ncaps; k++) {
        const NovaHidCap *c = &p->pp->caps[k];
        if (!wanted(c)) continue;
        for (UINT f = 0; f < c->count; f++) {
            WORD u = usage_of(c, f);
            if (c->page == PAGE_BUTTON) { if (u >= 1 && u <= 32 && u > i->buttons) i->buttons = (BYTE)u; }
            else if (u >= 0x30 && u <= 0x37) i->axes |= (BYTE)(1u << (u - 0x30));
            else if (u == HAT || (u >= DPAD && u < DPAD + 4)) i->povs = 1;
        }
    }
}

/* Open the controller at node @n into @p; FALSE when it can't be yet */
static BOOL plugged(Pad *p, const NovaPnpNode *n)
{
    static const GUID hid = NOVA_IF_HID;
    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE;
    WCHAR path[200], name[64] = L"";
    HIDD_ATTRIBUTES a = { sizeof(a) };
    PHIDP_PREPARSED_DATA pp = NULL;
    nova_pnp_iface_path(n, &hid, path, 200);
    HANDLE h = CreateFileW(path, GENERIC_READ, share, NULL, OPEN_EXISTING, 0, NULL);     /* (to ask it things) */
    HANDLE r = CreateFileW(path, GENERIC_READ, share, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    HANDLE ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    BOOL ok = h != INVALID_HANDLE_VALUE && r != INVALID_HANDLE_VALUE && ev && HidD_GetAttributes(h, &a) &&
              HidD_GetPreparsedData(h, &pp);
    UINT len = ok ? ((const NovaHidP *)pp)->rlen[0] : 0;
    Wait *w = len >= 2 ? HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Wait) + len) : NULL;
    BYTE *now = w ? HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, len) : NULL;
    if (now) {
        memset(p, 0, sizeof(*p));
        p->node = n->id;
        p->h = r;
        p->pp = (const NovaHidP *)pp;
        p->wait = w;
        w->io.hEvent = ev;
        NovaPadInfo *i = &p->info;
        i->serial = 0x10000 + n->id;                         /* (the kernel counts its own from 1) */
        i->vid = a.VendorID;
        i->pid = a.ProductID;
        i->kind = NOVA_PAD_HID;
        i->xuser = -1;
        i->usage = (WORD)(p->pp->page << 8 | (p->pp->usage & 0xFF));
        i->node = n->id;
        HidD_GetProductString(h, name, sizeof(name));
        for (int k = 0; name[k] && k < (int)sizeof(i->name) - 1; k++) i->name[k] = name[k] < 0x80 ? (char)name[k] : '?';
        if (!name[0]) lstrcpyA(i->name, i->usage == 0x0104 ? "USB Joystick" : "USB Gamepad");
        facts(p);
        p->st.pov = -1;
        for (int k = 0; k < NOVA_PAD_AXES; k++) p->st.axis[k] = 32768;
        /* How it stands now, from a controller that says so when asked: a
         * report only comes when something on it moves */
        for (int k = 0; k < p->pp->ncaps && !now[0]; k++) if (wanted(&p->pp->caps[k])) now[0] = p->pp->caps[k].id;
        BOOL told = HidD_GetInputReport(h, now, len);
        next_report(p);
        if (p->h) take_reports(p);
        if (p->h && told) decode(p, now, len);
        ok = p->h != NULL;
        HeapFree(GetProcessHeap(), 0, now);
    } else {
        ok = FALSE;
        if (w) HeapFree(GetProcessHeap(), 0, w);
        if (pp) HidD_FreePreparsedData(pp);
        if (ev) CloseHandle(ev);
        if (r != INVALID_HANDLE_VALUE) CloseHandle(r);
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return ok;
}

static BOOL is_controller(const NovaPnpNode *n)
{
    if (!nova_pnp_prefix(n->instance, "HID\\") || !(n->flags & NOVA_PNP_PRESENT)) return FALSE;
    for (const char *c = n->hwids; *c; c += strlen(c) + 1)
        if (!lstrcmpiA(c, "HID_DEVICE_SYSTEM_GAME")) return TRUE;
    return FALSE;
}

/* The entry for node @id: its own from before, else a free one, else one
 * whose controller is gone; NULL when all are in use */
static Pad *entry_for(DWORD id)
{
    Pad *spare = NULL;
    for (int i = 0; i < HIDPAD_MAX; i++) {
        Pad *p = &g_pad[i];
        if (p->node == id) return p;
        if (!p->h && (!spare || (spare->node && !p->node))) spare = p;
    }
    return spare;
}

/* Look for controllers that came, when the device tree changed (@now) or
 * one was not ready */
static void look(void)
{
    DWORD now = GetTickCount();
    if (g_scanned && now - g_looked < LOOK_MS) return;
    g_looked = now;
    static NovaPnpRead q;
    q.after = g_seen;
    q.wait_ms = 0;
    q.max = 32;
    nova_pnp_events(&q);
    if (g_scanned && q.newest == g_seen && !g_again) return;
    g_seen = q.newest;
    g_scanned = TRUE;
    g_again = FALSE;
    static NovaPnpNode n;
    DWORD count = nova_pnp_count();
    for (DWORD id = 1; id <= count; id++) {
        if (!nova_pnp_node(id, &n) || !is_controller(&n)) continue;
        Pad *p = entry_for(id);
        if (p && !p->h && !plugged(p, &n)) g_again = TRUE;
    }
}

/* ---- for DirectInput and winmm ---- */

DWORD PadsPresent(void)
{
    DWORD m = nova_pad_present();
    AcquireSRWLockExclusive(&g_lock);
    look();
    for (int i = 0; i < HIDPAD_MAX; i++) {
        if (g_pad[i].h) take_reports(&g_pad[i]);
        if (g_pad[i].h) m |= 1u << (NOVA_PAD_SLOTS + i);
    }
    ReleaseSRWLockExclusive(&g_lock);
    return m;
}

static BOOL read_pad(int slot, NovaPadInfo *info, NovaPadState *st)
{
    if (slot < NOVA_PAD_SLOTS || slot >= PADS_MAX) return FALSE;
    Pad *p = &g_pad[slot - NOVA_PAD_SLOTS];
    AcquireSRWLockExclusive(&g_lock);
    if (!p->h) look();                                       /* (it may be back) */
    if (p->h) take_reports(p);
    BOOL ok = p->h != NULL;
    if (ok && info) *info = p->info;
    if (ok && st) *st = p->st;
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

BOOL PadsInfo(int slot, NovaPadInfo *i)
{
    return slot >= 0 && slot < NOVA_PAD_SLOTS ? nova_pad_info(slot, i) : read_pad(slot, i, NULL);
}

BOOL PadsState(int slot, NovaPadState *st)
{
    return slot >= 0 && slot < NOVA_PAD_SLOTS ? nova_pad_state(slot, st) : read_pad(slot, NULL, st);
}
