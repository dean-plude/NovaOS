/*
 * bootlog.h — boot logs on installation media and opted-in installed disks
 *
 * A PC without a serial port (most laptops) shows nothing of the kernel's
 * log once the desktop is up.  Started from the ISO written to a USB
 * stick, NovaOS writes its log into \EFI\NOVA\bootlog.txt on that stick
 * as it goes, so the stick can be read on another computer after a hang.
 * The file is set aside on the ISO (scripts/create-iso.sh, 1 MiB) and
 * written in place, sector by sector: no FAT metadata changes, so the
 * stick's read-only drive letter stays valid.
 * The diagnostic installer reserves desktop.log on the target EFI partition.
 * On a later live boot it can copy the disk log to ssdboot.log on the USB.
 */

#pragma once

#include "block.h"

struct FatVol;
bool      BootLogSeedDisk(struct FatVol *esp, UINT32 dir);
void      BootLogAttachInstalled(void);
/* A USB stick arrived: attach the live log or the opt-in desktop trace. */
void      BootLogAttach(BlockDev *d);
/* Write what was logged since the last time, at most once a second
 * (called often, from the desktop thread) */
void      BootLogPoll(void);
/* Ask the writer to flush promptly without waiting in the caller. */
void      BootLogRequest(void);
/* Write it now (before restarting or shutting down) */
void      BootLogSync(void);
/* A kernel fault is about to halt this CPU: write the log one last time
 * if the log is free (best effort; the storage stack may be what faulted) */
void      BootLogPanic(void);
/* The USB stick reserved for the log, or NULL. Installed disks stay usable. */
BlockDev *BootLogDevice(void);
