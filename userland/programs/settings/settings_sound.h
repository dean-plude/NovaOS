/* Sound endpoints and controls belong to the Win32 Settings process. */
#pragma once

#include <mfobjects.h>
#include <propkeydef.h>

typedef struct SoundEnumerator SoundEnumerator;
typedef struct SoundCollection SoundCollection;
typedef struct SoundEndpoint SoundEndpoint;
typedef struct SoundProperties SoundProperties;
typedef struct SoundVolume SoundVolume;
__declspec(dllimport) HRESULT WINAPI NovaSetDefaultAudioEndpoint(LPCWSTR endpoint);

struct SoundEnumerator {
    const struct {
        IUnknownVtbl base;
        HRESULT (STDMETHODCALLTYPE *EnumAudioEndpoints)(SoundEnumerator *, INT, DWORD, SoundCollection **);
        HRESULT (STDMETHODCALLTYPE *GetDefaultAudioEndpoint)(SoundEnumerator *, INT, INT, SoundEndpoint **);
        HRESULT (STDMETHODCALLTYPE *GetDevice)(SoundEnumerator *, LPCWSTR, SoundEndpoint **);
    } *vt;
};

struct SoundCollection {
    const struct {
        IUnknownVtbl base;
        HRESULT (STDMETHODCALLTYPE *GetCount)(SoundCollection *, UINT *);
        HRESULT (STDMETHODCALLTYPE *Item)(SoundCollection *, UINT, SoundEndpoint **);
    } *vt;
};

struct SoundEndpoint {
    const struct {
        IUnknownVtbl base;
        HRESULT (STDMETHODCALLTYPE *Activate)(SoundEndpoint *, REFIID, DWORD, PROPVARIANT *, void **);
        HRESULT (STDMETHODCALLTYPE *OpenPropertyStore)(SoundEndpoint *, DWORD, SoundProperties **);
        HRESULT (STDMETHODCALLTYPE *GetId)(SoundEndpoint *, LPWSTR *);
        HRESULT (STDMETHODCALLTYPE *GetState)(SoundEndpoint *, DWORD *);
    } *vt;
};

struct SoundProperties {
    const struct {
        IUnknownVtbl base;
        HRESULT (STDMETHODCALLTYPE *GetCount)(SoundProperties *, DWORD *);
        HRESULT (STDMETHODCALLTYPE *GetAt)(SoundProperties *, DWORD, PROPERTYKEY *);
        HRESULT (STDMETHODCALLTYPE *GetValue)(SoundProperties *, const PROPERTYKEY *, PROPVARIANT *);
    } *vt;
};

struct SoundVolume {
    const struct {
        IUnknownVtbl base;
        void *register_notify, *unregister_notify, *channel_count, *set_level;
        HRESULT (STDMETHODCALLTYPE *SetMasterVolumeLevelScalar)(SoundVolume *, float, const GUID *);
        void *get_level;
        HRESULT (STDMETHODCALLTYPE *GetMasterVolumeLevelScalar)(SoundVolume *, float *);
        void *set_ch_level, *set_ch_scalar, *get_ch_level, *get_ch_scalar;
        HRESULT (STDMETHODCALLTYPE *SetMute)(SoundVolume *, BOOL, const GUID *);
        HRESULT (STDMETHODCALLTYPE *GetMute)(SoundVolume *, BOOL *);
    } *vt;
};

static const GUID sound_class = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static const GUID sound_enum_iid = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static const GUID sound_volume_iid = {0x5cdf2c82, 0x841e, 0x4546, {0x97, 0x22, 0x0c, 0xf7, 0x40, 0x78, 0x22, 0x9a}};
DEFINE_PROPERTYKEY(sound_friendly_name, 0xa45c254e, 0xdf1c, 0x4efd, 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0, 14);

enum { SOUND_RENDER, SOUND_CAPTURE, SOUND_FLOW_COUNT, SOUND_ACTIVE = 1, SOUND_CONSOLE = 0, SOUND_STGM_READ = 0 };

typedef struct {
    LPWSTR id;
    char name[288];
    unsigned volume;
    BOOL primary, muted, adjustable;
} SoundDevice;

typedef struct {
    SoundDevice devices[NOVA_WM_SETTINGS_SOUND_DEVICES];
    unsigned count;
} SoundFlow;

static SoundEnumerator *sound_enum;
static bool sound_com_initialized;
static SoundFlow sound_flows[SOUND_FLOW_COUNT];

static void sound_release(void *object)
{
    IUnknown *unknown = object;
    if (unknown) unknown->lpVtbl->Release(unknown);
}

static void sound_free_flow(SoundFlow *flow)
{
    for (unsigned i = 0; i < flow->count; ++i) CoTaskMemFree(flow->devices[i].id);
    flow->count = 0;
}

static void start_sound(void)
{
    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    sound_com_initialized = SUCCEEDED(init);
    if (sound_com_initialized || init == RPC_E_CHANGED_MODE)
        CoCreateInstance(&sound_class, NULL, CLSCTX_INPROC_SERVER, &sound_enum_iid, (void **)&sound_enum);
}

static void stop_sound(void)
{
    for (unsigned i = 0; i < SOUND_FLOW_COUNT; ++i) sound_free_flow(&sound_flows[i]);
    sound_release(sound_enum);
    sound_enum = NULL;
    if (sound_com_initialized) CoUninitialize();
    sound_com_initialized = false;
}

static SoundVolume *sound_endpoint_volume(SoundEndpoint *endpoint)
{
    SoundVolume *volume = NULL;
    if (FAILED(endpoint->vt->Activate(endpoint, &sound_volume_iid, CLSCTX_INPROC_SERVER, NULL, (void **)&volume)))
        return NULL;
    return volume;
}

static void read_sound_device(SoundEndpoint *endpoint, SoundDevice *device)
{
    SoundProperties *properties = NULL;
    if (SUCCEEDED(endpoint->vt->OpenPropertyStore(endpoint, SOUND_STGM_READ, &properties)) && properties) {
        PROPVARIANT name = {0};
        if (SUCCEEDED(properties->vt->GetValue(properties, &sound_friendly_name, &name)) &&
            name.vt == VT_LPWSTR && name.pwszVal)
            WideCharToMultiByte(CP_UTF8, 0, name.pwszVal, -1, device->name, sizeof(device->name), NULL, NULL);
        PropVariantClear(&name);
        sound_release(properties);
    }
    if (!device->name[0]) strcpy(device->name, "Audio device");

    SoundVolume *volume = sound_endpoint_volume(endpoint);
    if (volume) {
        float scalar;
        device->adjustable = SUCCEEDED(volume->vt->GetMasterVolumeLevelScalar(volume, &scalar)) &&
                             scalar >= 0.0f && scalar <= 1.0f &&
                             SUCCEEDED(volume->vt->GetMute(volume, &device->muted));
        if (device->adjustable) device->volume = (unsigned)(scalar * 65536.0f + 0.5f);
        sound_release(volume);
    }
}

static void read_sound_flow(INT flow, SoundFlow *result)
{
    SoundEndpoint *primary = NULL;
    LPWSTR primary_id = NULL;
    if (SUCCEEDED(sound_enum->vt->GetDefaultAudioEndpoint(sound_enum, flow, SOUND_CONSOLE, &primary)) && primary) {
        primary->vt->GetId(primary, &primary_id);
        sound_release(primary);
    }

    SoundCollection *collection = NULL;
    if (SUCCEEDED(sound_enum->vt->EnumAudioEndpoints(sound_enum, flow, SOUND_ACTIVE, &collection)) && collection) {
        UINT count = 0;
        collection->vt->GetCount(collection, &count);
        for (UINT i = 0; i < count && result->count < NOVA_WM_SETTINGS_SOUND_DEVICES; ++i) {
            SoundEndpoint *endpoint = NULL;
            if (FAILED(collection->vt->Item(collection, i, &endpoint)) || !endpoint) continue;
            SoundDevice *device = &result->devices[result->count];
            if (SUCCEEDED(endpoint->vt->GetId(endpoint, &device->id)) && device->id) {
                device->primary = primary_id && !lstrcmpiW(primary_id, device->id);
                read_sound_device(endpoint, device);
                ++result->count;
            }
            sound_release(endpoint);
        }
        sound_release(collection);
    }
    CoTaskMemFree(primary_id);
}

static bool same_sound_flow(const SoundFlow *left, const SoundFlow *right)
{
    if (left->count != right->count) return false;
    for (unsigned i = 0; i < left->count; ++i) {
        const SoundDevice *a = &left->devices[i], *b = &right->devices[i];
        if (lstrcmpiW(a->id, b->id) || strcmp(a->name, b->name) || a->volume != b->volume ||
            a->primary != b->primary || a->muted != b->muted || a->adjustable != b->adjustable) return false;
    }
    return true;
}

static bool refresh_sound(void)
{
    if (!sound_enum) return false;
    bool changed = false;
    for (INT i = 0; i < SOUND_FLOW_COUNT; ++i) {
        SoundFlow next = {0};
        read_sound_flow(i, &next);
        if (!same_sound_flow(&sound_flows[i], &next)) changed = true;
        sound_free_flow(&sound_flows[i]);
        sound_flows[i] = next;
    }
    return changed;
}

static int sound_height(void)
{
    unsigned input_count = sound_flows[SOUND_CAPTURE].count;
    return SettingsSoundInputY(sound_flows[SOUND_RENDER].count) + SETTINGS_SOUND_HEAD +
           (input_count ? (int)input_count : 1) * SETTINGS_SOUND_ROW;
}

static int sound_slider_width(int width)
{
    /* Preserve the legacy slider width when there is room for the name. */
    int available = width - 144;
    return available < SETTINGS_SOUND_SLIDER ? available : SETTINGS_SOUND_SLIDER;
}

static void paint_sound_row(const SoundDevice *device, int x, int y, int w)
{
    GdiRoundRect(SETTINGS_RECT(x, y, w, SETTINGS_SOUND_CARD), 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundRect(SETTINGS_RECT(x + 16, y + 14, 16, 16), 8, device->primary ? UI_ACCENT : UI_LINE, GDI_TRANSPARENT);
    GdiRoundRect(SETTINGS_RECT(x + 18, y + 16, 12, 12), 6, UI_CARD, GDI_TRANSPARENT);
    if (device->primary) GdiRoundRect(SETTINGS_RECT(x + 20, y + 18, 8, 8), 4, UI_ACCENT, GDI_TRANSPARENT);
    int width = sound_slider_width(w);
    int slider = SettingsSoundSliderX(x, w) + SETTINGS_SOUND_SLIDER - width;
    int label_end = slider - 10, default_x = slider - 20 - GdiTextW("Default");
    if (device->primary && default_x >= x + 60 + GdiTextW(device->name)) {
        GdiTextT(default_x, y + 14, "Default", UI_TEXT2);
        label_end = default_x - 6;
    }
    settings_draw_column(SETTINGS_RECT(x + 44, y + 14, label_end - x - 44, 20), device->name, UI_TEXT, DT_LEFT);
    GdiRoundRect(SETTINGS_RECT(slider, y + 20, width, 4), 2, UI_LINE, GDI_TRANSPARENT);
    if (!device->adjustable) return;

    int amount = (int)(width * device->volume / 65536u);
    GdiColor color = device->muted ? UI_TEXT2 : UI_ACCENT;
    if (amount) GdiRoundRect(SETTINGS_RECT(slider, y + 20, amount, 4), 2, color, GDI_TRANSPARENT);
    GdiRoundRect(SETTINGS_RECT(slider + amount - 7, y + 15, 14, 14), 7, color, GDI_TRANSPARENT);
    char percent[16];
    snprintf(percent, sizeof(percent), "%u%%", (device->volume * 100 + 32768) / 65536u);
    const char *value = device->muted ? "Muted" : percent;
    GdiTextT(x + w - 16 - GdiTextW(value), y + 14, value, UI_TEXT2);
}

static void paint_sound(int x, int y, int w)
{
    for (INT flow = 0; flow < SOUND_FLOW_COUNT; ++flow) {
        const SoundFlow *devices = &sound_flows[flow];
        int top = y + (flow == SOUND_CAPTURE ? SettingsSoundInputY(sound_flows[SOUND_RENDER].count) : 0);
        GdiTextBold(x, top, flow == SOUND_CAPTURE ? "Input devices" : "Output devices", UI_TEXT);
        if (!devices->count) {
            const char *label = !sound_enum ? "Sound information unavailable" :
                                flow == SOUND_CAPTURE ? "No input devices found" : "No output devices found";
            GdiRoundRect(SETTINGS_RECT(x, top + SETTINGS_SOUND_HEAD, w, SETTINGS_SOUND_CARD), 6, UI_CARD, GDI_TRANSPARENT);
            GdiTextT(x + 16, top + SETTINGS_SOUND_HEAD + 14, label, UI_TEXT);
        }
        for (unsigned i = 0; i < devices->count; ++i)
            paint_sound_row(&devices->devices[i], x, top + SETTINGS_SOUND_HEAD + (int)i * SETTINGS_SOUND_ROW, w);
    }
}

static void sound_click(int x, int y, int width)
{
    if (!sound_enum || x < 0 || x >= width) return;
    int input = SettingsSoundInputY(sound_flows[SOUND_RENDER].count);
    const SoundFlow *flow = &sound_flows[y >= input ? SOUND_CAPTURE : SOUND_RENDER];
    int row_y = y - SETTINGS_SOUND_HEAD - (y >= input ? input : 0);
    if (row_y < 0 || row_y % SETTINGS_SOUND_ROW >= SETTINGS_SOUND_CARD) return;
    unsigned index = (unsigned)row_y / SETTINGS_SOUND_ROW;
    if (index >= flow->count) return;

    int track_width = sound_slider_width(width);
    int slider = SettingsSoundSliderX(0, width) + SETTINGS_SOUND_SLIDER - track_width;
    bool toggle_mute = x >= width - 63;
    if (!toggle_mute && (x < slider - 8 || x > slider + track_width + 8)) {
        if (!flow->devices[index].primary && SUCCEEDED(NovaSetDefaultAudioEndpoint(flow->devices[index].id)))
            refresh_sound();
        return;
    }
    if (!flow->devices[index].adjustable || track_width <= 0) return;

    SoundEndpoint *endpoint = NULL;
    if (FAILED(sound_enum->vt->GetDevice(sound_enum, flow->devices[index].id, &endpoint)) || !endpoint) return;
    DWORD state = 0;
    SoundVolume *volume = SUCCEEDED(endpoint->vt->GetState(endpoint, &state)) && (state & SOUND_ACTIVE)
                       ? sound_endpoint_volume(endpoint) : NULL;
    if (volume) {
        if (toggle_mute) {
            BOOL muted;
            if (SUCCEEDED(volume->vt->GetMute(volume, &muted))) volume->vt->SetMute(volume, !muted, NULL);
        } else {
            int position = x - slider;
            if (position < 0) position = 0;
            if (position > track_width) position = track_width;
            if (SUCCEEDED(volume->vt->SetMasterVolumeLevelScalar(volume, (float)position / track_width, NULL)))
                volume->vt->SetMute(volume, FALSE, NULL);
        }
        sound_release(volume);
    }
    sound_release(endpoint);
    refresh_sound();
}
