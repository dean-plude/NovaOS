/*
 * update.h — updating an installed NovaOS to a newer build
 *
 * An installed NovaOS is two files on its EFI System Partition: the boot
 * loader (\EFI\BOOT\BOOTX64.EFI) and the kernel (\EFI\NOVA\kernel.elf),
 * which carries every system DLL and program in it (they are unpacked
 * onto drive C: at each start and never saved to disk).  So an update
 * replaces those two files, and only while the old ones are not in use:
 * a pending rename, carried out by the boot loader and the new kernel
 * rather than by the session that downloaded it.
 *
 * 1. The update service (userland/programs/novaupdate.c) reads the update
 *    channel, checks its signature and downloads the two files it names.
 * 2. Stage (UpdateStage): each file's SHA-256 must be the channel's, and
 *    the kernel's stamped version the one the channel names.  They are
 *    written to the ESP as \EFI\NOVA\kernel.new and bootx64.new, read
 *    back, and then \EFI\NOVA\update.pnd ("pending") marks the update as
 *    ready.  Nothing the running system uses has changed yet.
 * 3. Restart: the boot loader sees the mark, turns it into update.try
 *    ("trying") and starts kernel.new once.
 * 4. The new kernel reaches the desktop (its loop answering, and an
 *    account signed in or the sign-in screen up, as Windows counts a
 *    boot as good at logon) and finishes the update: kernel.elf becomes
 *    kernel.old, kernel.new becomes kernel.elf, the new loader replaces
 *    BOOTX64.EFI, and the mark is deleted.
 *
 * If the new kernel never gets that far (it stops, hangs, stops making
 * progress, or the PC is reset), the boot loader finds the "trying" mark
 * at the next start, starts the old kernel.elf again and tells it so,
 * and the old NovaOS throws the update away.  While it starts, the
 * update's kernel is watched: a stop restarts the PC (KeFatalStop), the
 * hardware watchdog (hal/watchdog.h: the firmware's WDAT one, else the
 * chipset's TCO timer) resets it when the kernel hangs
 * with its interrupts off, and a start that makes no progress for
 * UPDATE_STALL_SECONDS restarts it too.  Live from the installation disc
 * or stick there is nothing to update.
 */

#pragma once

#include "../include/types.h"
#include "../include/boot_protocol.h"
#include "../ke/version.h"

#define UPDATE_KEY             "Machine\\SOFTWARE\\NovaOS\\Update"

/* An update's first start that has not reached the desktop for this long
 * since its last step forward is restarted (and so rolled back) */
#define UPDATE_STALL_SECONDS   90
/* ... and the hardware watchdog resets it this long after the kernel
 * last answered (the watching thread reloads it every second) */
#define UPDATE_HANG_SECONDS    60

/* Early boot: the update flags the boot loader passed */
void UpdateBootInfo(const BootInfo *info);
/* PCI is enumerated and threads can be made: on an update's first start,
 * start the hardware watchdog and the thread that watches the start */
void UpdateBootWatch(void);
/* The start moved on to @step (a string that lives forever): on an
 * update's first start, the watchdogs count from now */
void UpdateBootProgress(const char *step);
/* Each turn of the desktop's loop; @signed_in: an account is signed in,
 * or the sign-in screen waits for one.  On an update's first start, the
 * start counts as good once the desktop has answered for 3 s with
 * @signed_in, and the update is finished (on the watching thread); on
 * every start that is also when recovery.h's failed-start count is
 * cleared */
void UpdateDesktopTurn(bool signed_in);
/* The start counts as good now (a PC with no screen has no desktop to
 * wait for) */
void UpdateBootGood(void);
/* Interrupts are on: throw away an update that failed to start (on a
 * thread of its own) */
void UpdateBootDone(void);
/* What happened to the last update at this start ("" if nothing):
 * "NovaOS was updated from 0.1.0 to 0.1.1." or why it was not */
const char *UpdateBootNotice(void);

/* Write the update whose files the service downloaded beside the running
 * system (step 2; @loader may be NULL).  Takes as long as reading and
 * writing them; false with why in @err */
typedef struct { const char *path; UINT8 sha256[32]; } UpdateFile;     /* (@path on drive C:) */
bool UpdateStage(const UpdateFile *kernel, const UpdateFile *loader, const char *version, char *err, int cap);
/* The version that waits for the next restart, "" if none does */
const char *UpdateReadyVersion(void);

/* The EFI System Partition NovaOS started from, for recovery.c: mounted
 * with \EFI\NOVA's cluster in *@nova_dir and held by the caller alone
 * (an update waits) until UpdateEspClose; NULL if there is none */
struct FatVol;
struct FatVol *UpdateEspOpen(UINT32 *nova_dir);
bool UpdateEspSync(struct FatVol *esp);
void UpdateEspClose(struct FatVol *esp);
