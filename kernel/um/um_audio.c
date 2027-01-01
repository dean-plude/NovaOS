/*
 * um_audio.c — the sound devices, for the mixer (audiodg.exe, novasound.h)
 *
 * The mixer has them as a UO_AUDIO handle, so that they fall silent when it
 * ends.  Programs' streams are between them and the mixer.
 */

#include "um_internal.h"
#include "../ke/probe.h"
#include "../mm/vmm.h"
#include "../lib/string.h"
#include "../drivers/audio.h"

#define FAILED ((UINT64)(INT64)-1)

static void mixer_gone(UmObject *o) { (void)o; AudioMixerClose(); }

static UINT64 mixer_open(void)
{
    if (!um_caller_is_admin()) return 0;                 /* (it hears every microphone; services run as one) */
    UmObject *o = kzalloc(sizeof(*o));
    if (!o) return 0;
    if (!AudioMixerOpen()) { kfree(o); return 0; }
    o->type = UO_AUDIO;
    o->refs = 1;
    o->destroy = mixer_gone;
    UINT64 h = um_handle_new_object(UmCurrent(), o);
    um_ob_unref(o);
    return h;
}

/* A NovaSoundIo's frames, in or out */
static UINT64 carry(UINT64 op, UINT64 ptr)
{
    NovaSoundIo io;
    if (!NT_SUCCESS(CopyFromUser(&io, (const void *)(uintptr_t)ptr, sizeof(io)))) return FAILED;
    void *b = kmalloc(NOVASOUND_IO), *user = (void *)(uintptr_t)io.buffer;
    if (!b) return FAILED;
    UINT64 r = FAILED;
    if (op == SOUND_PLAY) {
        size_t n = (size_t)io.frames * 4;
        if (n <= NOVASOUND_IO && NT_SUCCESS(CopyFromUser(b, user, n)) && AudioMixerPlay(io.id, io.at, b, io.frames)) r = 0;
    } else {
        UINT32 frame = 0;
        r = AudioMixerRecorded(io.id, b, NOVASOUND_IO, io.frames, &frame);
        if (r && !NT_SUCCESS(CopyToUser(user, b, (size_t)r * frame))) r = FAILED;
    }
    kfree(b);
    return r;
}

static UINT64 headset(UINT64 ptr)
{
    NovaHeadsetAsk q;
    if (!NT_SUCCESS(CopyFromUser(&q, (const void *)(uintptr_t)ptr, sizeof(q))) || q.size > NOVASOUND_PACKET) return FAILED;
    void *user = (void *)(uintptr_t)q.buffer;
    UINT8 *b = kmalloc(NOVASOUND_PACKET);
    if (!b) return FAILED;
    bool ok = q.op != HEADSET_SEND || NT_SUCCESS(CopyFromUser(b, user, q.size));
    UINT32 op = q.op;
    ok = ok && BthAudioCall(&q, b);
    if (ok && op == HEADSET_RECEIVE) ok = NT_SUCCESS(CopyToUser(user, b, q.size));
    kfree(b);
    return NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, &q, sizeof(q))) && ok ? 0 : FAILED;
}

/* NtNovaAudioCtl(h, SOUND_*, arg, ptr) */
static UINT64 sys_ctl(UINT64 a1, UINT64 op, UINT64 arg, UINT64 ptr)
{
    if (op == SOUND_OPEN) return mixer_open();
    UmObject *o = um_handle_object(UmCurrent(), a1, UO_AUDIO);
    if (!o) return FAILED;
    um_ob_unref(o);
    if (op == SOUND_TICK) {
        NovaSoundState s;
        AudioMixerTick(&s);
        return NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, &s, sizeof(s))) ? 0 : FAILED;
    }
    if (op == SOUND_NAME) {
        NovaSoundName n;
        return AudioMixerName((UINT32)arg, &n) && NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, &n, sizeof(n))) ? 0 : FAILED;
    }
    if (op == SOUND_HEADSETS) {
        NovaHeadsets s;
        BthAudioList((UINT32)arg, &s);
        return NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, &s, sizeof(s))) ? 0 : FAILED;
    }
    if (op == SOUND_HEADSET) return headset(ptr);
    if (op == SOUND_RECORD) return AudioMixerRecord((UINT32)arg, ptr != 0) ? 0 : FAILED;
    return op == SOUND_PLAY || op == SOUND_RECORDED ? carry(op, ptr) : FAILED;
}

void um_audio_syscalls_init(void) { um_install(SYSCALL_NtNovaAudioCtl, sys_ctl); }
