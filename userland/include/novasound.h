/*
 * novasound.h — sound: the programs, the mixer and the kernel
 *
 * The mixer is a service, audiodg.exe (Windows Audio, "Audiosrv").
 *
 * A program's streams are pieces of memory it shares with the service
 * (NovaSoundShare): a ring of stereo s16 frames that one of them fills and
 * the other empties, and what the program wants done with it.  ntdll.dll's
 * NovaAudio* functions have the program's half (userland/ntdll/
 * ntdll_audio.c); winmm, mmdevapi, dsound and xaudio2 call them.  A stream
 * is announced on the service's pipe, NOVASOUND_PIPE, as is everything
 * about devices (NovaSoundAsk).
 *
 * The kernel (kernel/drivers/audio.c) has the sound cards' rings.  The
 * service opens them with NtNovaAudioCtl(0, SOUND_OPEN): one process has
 * them, an administrator's or the system's, until the handle closes.  With
 * that handle NtNovaAudioCtl takes the other SOUND_* operations.
 *
 * Everything here is plain C: the kernel includes it too.
 */
#pragma once

#define NOVASOUND_LEAD_MS  80           /* the mixer stays this far ahead of an output */
#define NOVASOUND_TICK_MS  10
#define NOVASOUND_FULL     65536u       /* full volume */
#define NOVASOUND_EACH     8            /* devices of a direction, at most */

/* ---------------------------------------------------------------------------
 * The service and the kernel
 * ------------------------------------------------------------------------- */
enum {
    SOUND_OPEN,             /* (no handle) the sound cards' rings: a handle, or 0 */
    SOUND_TICK,             /* sleeps until the next tick; ptr -> NovaSoundState; 0 */
    SOUND_NAME,             /* arg a device's id; ptr -> NovaSoundName; 0 */
    SOUND_PLAY,             /* ptr = NovaSoundIo: into an output's ring; 0 */
    SOUND_RECORD,           /* arg an input's id, ptr = 1 or 0: it records, or stops; 0 */
    SOUND_RECORDED,         /* ptr = NovaSoundIo: an input's new frames; how many */
    SOUND_HEADSETS,         /* arg = @changes as last seen (sleeps until there are more, or a second); ptr -> NovaHeadsets; 0 */
    SOUND_HEADSET,          /* ptr = NovaHeadsetAsk; 0 */
};

#define NOVASOUND_IO  0x4000            /* the most bytes one operation carries */

typedef struct {
    unsigned id, input;
    unsigned rate, channels;            /* (an output's: always 2) */
    unsigned long long at;              /* an output: the frame it is playing, counted since it was attached */
} NovaSoundCard;

typedef struct {
    unsigned count, louder, quieter, mute;      /* how often the volume keys were pressed since the last tick */
    NovaSoundCard card[NOVASOUND_EACH * 2];     /* oldest first */
} NovaSoundState;

typedef struct { char name[96], key[96]; } NovaSoundName;       /* (the key: the same each time it is attached) */

/* @frames at frame @at of output @id; or from input @id, at most @frames */
typedef struct { unsigned id, frames; unsigned long long at, buffer; } NovaSoundIo;

/* Bluetooth headsets that are paired and whose sound services are on.  The
 * service speaks their profiles (audiodg/headset.c); the kernel has their
 * links (kernel/nt/bthaudio.c), and answers one call about each at a time */
#define NOVASOUND_HEADSETS 7
#define NOVASOUND_PACKET   2048         /* the most one packet carries */

typedef struct {
    unsigned id, kicks;                 /* kicks: how often it connected to us by itself */
    unsigned char addr[6], channel, stereo;     /* channel: its Hands-Free service's (0: off); stereo: its Audio Sink is on */
    char     name[64];
} NovaHeadset;
typedef struct { unsigned count, changes; NovaHeadset set[NOVASOUND_HEADSETS]; } NovaHeadsets;

enum {
    HEADSET_CONNECT,                    /* the radio's link to it, secured; links left open are closed */
    HEADSET_OPEN,                       /* @link, to the L2CAP channel @value; @size: the most a packet to it may carry */
    HEADSET_CLOSE,                      /* @link */
    HEADSET_SEND,                       /* @size bytes at @buffer, on @link */
    HEADSET_RECEIVE,                    /* what it sent next, at @buffer (NOVASOUND_PACKET of room): @size bytes on @link
                                         * (HEADSET_LINKS: nothing came within @value ms) */
};
enum { HEADSET_RFCOMM, HEADSET_SIGNAL, HEADSET_MEDIA, HEADSET_VOICE, HEADSET_LINKS };      /* voice: 16-bit 8 kHz samples */
#define HEADSET_UP 0x80000000u
typedef struct {
    unsigned id, op, link, value, size;
    unsigned open;                      /* -> a bit for each link that is open, HEADSET_UP while it is connected */
    unsigned long long buffer;
} NovaHeadsetAsk;

/* ---------------------------------------------------------------------------
 * The service and the programs
 * ------------------------------------------------------------------------- */
#define NOVASOUND_PIPE  "\\\\.\\pipe\\NovaAudio"

enum {                                  /* op */
    SOUNDC_OPEN,                        /* the stream whose memory is the caller's section @section */
    SOUNDC_DEVICES,                     /* -> @count, @device: of direction @input, oldest first */
    SOUNDC_VOLUME,                      /* device @id's (0: the default's): @left, @right, @mute */
    SOUNDC_DEFAULT,                     /* device @id is the default from now on */
};

typedef struct {
    unsigned id, is_default, rate;
    unsigned left, right, mute;         /* its volume, 0..NOVASOUND_FULL */
    char     name[96];
} NovaSoundDevice;

typedef struct {
    unsigned op, input, id, ok;
    unsigned long long section;
    unsigned left, right, mute, count;
    NovaSoundDevice device[NOVASOUND_EACH];
} NovaSoundAsk;

/* A stream.  @put and @got count frames without end (they wrap): frame f is
 * at f % @room in the ring, which begins NOVASOUND_FRAMES bytes in.  The
 * room is a power of two and at least twice what the stream may hold, so
 * that what a flush drops, or the oldest frames of a stream that records,
 * need not be out of the way first. */
#define NOVASOUND_FRAMES    4096
#define NOVASOUND_ROOM_MAX  (1u << 18)
typedef struct {
    /* the program's, set once */
    unsigned room, holds, input, pad0;
    /* the program's */
    volatile unsigned closed;
    volatile unsigned running;
    volatile unsigned rate;
    volatile unsigned left, right;      /* its own volume */
    volatile unsigned device;           /* the one it plays on or records from; 0 the default */
    volatile unsigned skip, take;       /* playing: another @take than @at_take: drop all before @skip, and convert afresh */
    /* each one's */
    volatile unsigned put;              /* who fills it: up to here */
    volatile unsigned got;              /* playing, the service: taken up to here */
    /* the service's */
    volatile unsigned beat;             /* milliseconds of the performance counter, every tick */
    volatile unsigned mixer;            /* a number of its own: which mixer has it; 0 none yet */
    /* playing: where its sound was at the last tick (read again if @seq is odd or has moved) */
    volatile unsigned seq;
    volatile unsigned at_take;          /* the @take the service has seen */
    volatile unsigned mixed;            /* frames before this one are in the device's ring */
    volatile unsigned ahead;            /* and it had this many of its own to play until there */
    volatile unsigned device_rate;
    unsigned pad2;
    volatile unsigned long long when;   /* the performance counter */
} NovaSoundShare;
