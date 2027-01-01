/*
 * audio.h — the sound devices: the rings that drivers play and record, and
 * the mixer's way to them
 *
 * Every device runs at its own rate: the HD Audio card at 48 kHz, a USB
 * device at the rate it was set to (usbaudio.c).  The mixer is outside the
 * kernel, audiodg.exe (userland/include/novasound.h).
 */

#pragma once

#include "../include/types.h"
#include "../../userland/include/novasound.h"

#define AUDIO_RATE 48000                /* a device that names no other */

/* A playback device: a ring of @bytes of interleaved s16 stereo frames at
 * @rate (0: 48 kHz) that the mixer keeps filled ahead of where the device
 * reads.
 * @position: the device's read offset in the ring (bytes, a whole frame).
 * @key (may be NULL: the name): what the device's saved volume and the
 * choice of default are kept under, the same each time it is attached
 * (a USB device's vendor, product and port) */
typedef struct {
    const char *name;
    const char *key;
    INT16      *ring;
    UINT32      bytes;
    UINT32      rate;
    UINT32    (*position)(void *ctx);
    void       *ctx;
} AudioOutput;

/* A recording device: a ring of @bytes of interleaved s16 frames of
 * @channels (0: 2, stereo) at @rate (0: 48 kHz) that the device writes;
 * the mixer makes stereo of other counts (the even channels left, the odd
 * ones right; mono on both).  @position: how far it has written (bytes, a
 * whole frame).  @run (may be NULL): start or stop recording; the mixer
 * reads on from the position it finds after starting it.  @run is called
 * with audio.c's lock held: it must not wait. */
typedef struct {
    const char *name;
    const char *key;                    /* (as an output's) */
    INT16      *ring;
    UINT32      bytes;
    UINT32      rate;
    UINT32      channels;
    UINT32    (*position)(void *ctx);
    void      (*run)(void *ctx, bool on);
    void       *ctx;
} AudioInput;

/* Probe the sound card; false when there is none (devices can still be
 * attached later) */
bool        AudioInit(void);
/* Attach @o (kept until detached), or false: there are too many.  One that
 * nothing plays on gets silence (its ring keeps streaming).  After
 * AudioOutputDetach returns, its ring is no longer touched. */
bool        AudioOutputAttach(const AudioOutput *o);
void        AudioOutputDetach(const AudioOutput *o);
/* The same for an input */
bool        AudioInputAttach(const AudioInput *i);
void        AudioInputDetach(const AudioInput *i);
/* Attached input @i started again (its ring at @ring now, of @bytes; its
 * position restarted, as after sleep): the mixer reads on from where it
 * is now, not from before; the old ring is no longer touched once this
 * returns */
void        AudioInputRestart(AudioInput *i, INT16 *ring, UINT32 bytes);

/* A volume key: louder (1), quieter (-1) or mute (0) */
void        AudioKey(int louder);

/* The mixer's calls (novasound.h's SOUND_*; um/um_audio.c) */
bool        AudioMixerOpen(void);
void        AudioMixerClose(void);
void        AudioMixerTick(NovaSoundState *out);
bool        AudioMixerName(UINT32 id, NovaSoundName *out);
bool        AudioMixerPlay(UINT32 id, UINT64 at, const INT16 *frames, UINT32 n);
bool        AudioMixerRecord(UINT32 id, bool on);
/* At most @most frames, that fit into @bytes; how many, of *@frame bytes each */
UINT32      AudioMixerRecorded(UINT32 id, void *out, UINT32 bytes, UINT32 most, UINT32 *frame);
/* ... and Bluetooth headsets (nt/bthaudio.c) */
void        BthAudioList(UINT32 seen, NovaHeadsets *out);
bool        BthAudioCall(NovaHeadsetAsk *q, UINT8 *data);
