/*
 * devices.c — the sound devices, their volumes and the defaults (audiodg.h)
 *
 * In each direction one device is the default: the one attached last,
 * until the user chooses another in Settings; when it leaves, the one
 * before it takes over.  The choice and the volumes are kept in the
 * registry (HKLM\SOFTWARE\NovaOS\Audio), each device by its key (a USB
 * device's vendor, product and port; the sound card's "HDA"), so they
 * survive a restart and a device plugged in again: a device keeps its
 * level, and while the chosen default is attached a device plugged in
 * after it does not take over (it does when the chosen one is absent, so
 * an unplugged favourite falls back to the newest device).
 */
#include "audiodg.h"

#define KEY "SOFTWARE\\NovaOS\\Audio\\"
#define FULL ((Volume){ NOVASOUND_FULL, NOVASOUND_FULL, false })

static Device g_d[MAX_DEVICES];
static int g_n;
static unsigned g_rank;
static NovaSoundName g_chosen[2];               /* the defaults that were chosen; "" none */

static const char *direction(bool input) { return input ? KEY "Capture" : KEY "Render"; }

/* -----------------------------------------------------------------------
 * The registry
 * ----------------------------------------------------------------------- */
static void get_text(bool input, const char *name, char out[96])
{
    DWORD n = 95;
    memset(out, 0, 96);
    if (RegGetValueA(HKEY_LOCAL_MACHINE, direction(input), name, RRF_RT_REG_SZ, NULL, out, &n)) out[0] = 0;
}

static void device_key(char out[200], bool input, const char *key) { snprintf(out, 200, "%s\\%s", direction(input), key); }

static bool get_num(const char *key, const char *name, DWORD *v)
{
    DWORD n = sizeof(*v);
    return !RegGetValueA(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_DWORD, NULL, v, &n);
}

/* A device's saved volume (full when none is saved) */
static Volume saved_volume(bool input, const char *key)
{
    Volume v = FULL;
    char k[200];
    DWORD x;
    device_key(k, input, key);
    if (get_num(k, "VolumeLeft", &x))  v.l = min(x, NOVASOUND_FULL);
    if (get_num(k, "VolumeRight", &x)) v.r = min(x, NOVASOUND_FULL);
    if (get_num(k, "Mute", &x))        v.mute = x != 0;
    return v;
}

static void save_volume(const Device *d)
{
    char k[200];
    DWORD l = d->vol.l, r = d->vol.r, mute = d->vol.mute;
    device_key(k, d->input, d->n.key);
    RegSetKeyValueA(HKEY_LOCAL_MACHINE, k, "VolumeLeft", REG_DWORD, &l, sizeof(l));
    RegSetKeyValueA(HKEY_LOCAL_MACHINE, k, "VolumeRight", REG_DWORD, &r, sizeof(r));
    RegSetKeyValueA(HKEY_LOCAL_MACHINE, k, "Mute", REG_DWORD, &mute, sizeof(mute));
}

void DevicesLoad(void)
{
    for (int input = 0; input < 2; input++) {
        get_text(input, "Default", g_chosen[input].key);
        get_text(input, "DefaultName", g_chosen[input].name);
    }
}

/* -----------------------------------------------------------------------
 * Which there are
 * ----------------------------------------------------------------------- */
Device *Devices(int *n) { *n = g_n; return g_d; }

static Device *by_id(bool input, unsigned id)
{
    for (int k = 0; k < g_n; k++) if (g_d[k].id == id && g_d[k].input == input) return &g_d[k];
    return NULL;
}

Device *DeviceFor(bool input, unsigned id)
{
    Device *d = id ? by_id(input, id) : NULL;
    if (d) return d;
    for (int k = 0; k < g_n; k++)
        if (g_d[k].input == input && (!d || g_d[k].rank > d->rank)) d = &g_d[k];
    return d;
}

/* It is the default that was chosen for its direction (by its key, or else
 * by its name) */
static bool preferred(bool input, const NovaSoundName *n)
{
    const NovaSoundName *c = &g_chosen[input];
    return c->key[0] && (!strcmp(n->key, c->key) || !strcmp(n->name, c->name));
}

static void say_default(const Device *d, const char *why)
{
    Say(d->input ? "[AUDIO] Recording from %s%s" : "[AUDIO] Playing on %s%s", d->n.name, why);
}

/* The newest becomes the default, unless the one that was chosen is there
 * and this is another: then it goes just below it */
static void attached(const NovaSoundCard *c)
{
    Device n = { .id = c->id, .rate = c->rate, .channels = c->channels, .input = c->input != 0 };
    if (!c->rate || !c->channels || NtNovaAudioCtl(g_cards, SOUND_NAME, c->id, &n.n)) return;
    Device *d = DeviceFor(n.input, 0);
    n.vol = saved_volume(n.input, n.n.key);
    n.rank = ++g_rank;
    bool stays = d && !preferred(n.input, &n.n) && preferred(n.input, &d->n);
    if (stays) d->rank = ++g_rank;
    g_d[g_n++] = n;
    if (stays) Say("[AUDIO] Attached %s (the chosen default stays)", n.n.name);
    else say_default(&n, "");
}

static void detached(Device *d)
{
    bool input = d->input, was_default = d == DeviceFor(input, 0);
    memmove(d, d + 1, (size_t)(g_d + --g_n - d) * sizeof(*d));
    Device *now = DeviceFor(input, 0);
    if (was_default && now) say_default(now, "");
    else if (!now) Say(input ? "[AUDIO] No sound input left" : "[AUDIO] No sound output left");
}

static void say_saved(const NovaSoundState *s)
{
    for (int input = 0; input < 2; input++) {
        const NovaSoundName *c = &g_chosen[input];
        bool there = false;
        NovaSoundName n;
        for (unsigned i = 0; i < s->count && !there; i++)
            there = (s->card[i].input != 0) == input && !NtNovaAudioCtl(g_cards, SOUND_NAME, s->card[i].id, &n) && preferred(input, &n);
        if (c->key[0]) Say("[AUDIO] Saved default %s: %s%s", input ? "input" : "output", c->name[0] ? c->name : c->key, there ? "" : " (not attached)");
    }
}

/* A volume key: 2% a press, on the default output */
static void keys(const NovaSoundState *s)
{
    Device *d = DeviceFor(false, 0);
    if (!d || !(s->louder | s->quieter | s->mute)) return;
    if (s->louder | s->quieter) {
        int v = (int)max(d->vol.l, d->vol.r) + 1311 * ((int)min(s->louder, 100) - (int)min(s->quieter, 100));
        d->vol.l = d->vol.r = (unsigned)min(max(v, 0), (int)NOVASOUND_FULL);
        d->vol.mute = false;
        Say("[SHELL] Volume %d%%", (int)((d->vol.l * 100 + 32768) / 65536));
    }
    for (unsigned i = min(s->mute, 2); i; i--) {
        d->vol.mute = !d->vol.mute;
        Say("[SHELL] Volume %s", d->vol.mute ? "muted" : "unmuted");
    }
    save_volume(d);
}

void DevicesLook(const NovaSoundState *s, bool first)
{
    if (first) say_saved(s);
    for (int k = g_n - 1; k >= 0; k--) {
        bool there = false;
        for (unsigned i = 0; i < s->count; i++) there |= s->card[i].id == g_d[k].id;
        if (!there) detached(&g_d[k]);
    }
    for (unsigned i = 0; i < s->count && i < MAX_DEVICES; i++) {
        bool input = s->card[i].input != 0;
        if (!by_id(input, s->card[i].id) && g_n < MAX_DEVICES) attached(&s->card[i]);
        Device *d = by_id(input, s->card[i].id);
        if (d) d->at = s->card[i].at;
    }
    keys(s);
}

/* -----------------------------------------------------------------------
 * What programs ask
 * ----------------------------------------------------------------------- */
bool DevicesAsk(NovaSoundAsk *q)
{
    bool input = q->input != 0;
    Device *def = DeviceFor(input, 0), *d = q->id ? by_id(input, q->id) : def;
    switch (q->op) {
    case SOUNDC_DEVICES:
        q->count = 0;
        for (int k = 0; k < g_n && q->count < NOVASOUND_EACH; k++) {
            if (g_d[k].input != input) continue;
            NovaSoundDevice *o = &q->device[q->count++];
            *o = (NovaSoundDevice){ .id = g_d[k].id, .is_default = &g_d[k] == def, .rate = g_d[k].rate,
                                    .left = g_d[k].vol.l, .right = g_d[k].vol.r, .mute = g_d[k].vol.mute };
            snprintf(o->name, sizeof(o->name), "%s", g_d[k].n.name);
        }
        return true;
    case SOUNDC_VOLUME:
        if (!d) return false;
        d->vol = (Volume){ min(q->left, NOVASOUND_FULL), min(q->right, NOVASOUND_FULL), q->mute != 0 };
        save_volume(d);
        return true;
    case SOUNDC_DEFAULT:
        if (!d || !q->id) return false;
        d->rank = ++g_rank;
        g_chosen[input] = d->n;
        say_default(d, " (chosen)");
        RegSetKeyValueA(HKEY_LOCAL_MACHINE, direction(input), "Default", REG_SZ, d->n.key, (DWORD)strlen(d->n.key) + 1);
        RegSetKeyValueA(HKEY_LOCAL_MACHINE, direction(input), "DefaultName", REG_SZ, d->n.name, (DWORD)strlen(d->n.name) + 1);
        return true;
    }
    return false;
}
