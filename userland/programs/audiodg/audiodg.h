/*
 * audiodg.h — the mixer's parts: the streams and what is mixed (mix.c),
 * the devices, their volumes and the defaults (devices.c), and Bluetooth
 * headsets, devices of its own beside the kernel's (headset.c)
 *
 * All of it runs under g_lock.
 */
#pragma once
#include <windows.h>
#include <winternl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <novasound.h>

#define MAX_DEVICES (NOVASOUND_EACH * 2)

extern SRWLOCK g_lock;
extern INT_PTR g_cards;                 /* the kernel's sound devices (SOUND_OPEN) */

/* A line on the debug log */
void Say(const char *fmt, ...);

/* -- headset.c --------------------------------------------------------- */
#define HEADSET_DEVICES 0x80000000u     /* their devices' ids; the kernel's are below */
/* A thread: connects every headset whose services are on */
DWORD WINAPI Headsets(LPVOID arg);
/* Their devices, added to the kernel's in @s */
void HeadsetCards(NovaSoundState *s);
/* SOUND_NAME, _RECORD, _PLAY or _RECORDED for device @id, the kernel's or a
 * headset's */
LONG_PTR CardCtl(unsigned op, unsigned id, void *arg);

/* -- devices.c --------------------------------------------------------- */
typedef struct { unsigned l, r; bool mute; } Volume;
typedef struct {
    unsigned id, rate, channels;
    bool     input;
    unsigned rank;                      /* when it was attached or chosen: the highest is the default */
    Volume   vol;                       /* its endpoint volume */
    NovaSoundName n;
    /* mix.c's */
    unsigned long long at, write;       /* an output: where it is, and how far it was mixed */
    bool     run;                       /* an input: it records */
} Device;

/* What was remembered: the defaults that were chosen */
void DevicesLoad(void);
/* The devices are those of @s now: the attached ones get their volume and
 * rank, and where each output is is noted.  @first: the first look */
void DevicesLook(const NovaSoundState *s, bool first);
Device *Devices(int *n);                /* oldest first */
/* Device @id of a direction if it is attached, else the default; NULL if there is none */
Device *DeviceFor(bool input, unsigned id);
/* SOUNDC_DEVICES, _VOLUME and _DEFAULT */
bool DevicesAsk(NovaSoundAsk *q);

/* -- mix.c ------------------------------------------------------------- */
/* A program's stream: its memory @m, @bytes of it, which it lets go of when
 * @program (a process) has ended; false if it makes no sense */
bool StreamAdd(NovaSoundShare *m, size_t bytes, HANDLE program);
/* One tick: mix ahead of every output, and hand out what was recorded.
 * @when: the performance counter as the devices were where they say */
void Mix(ULONGLONG when, unsigned ms);
