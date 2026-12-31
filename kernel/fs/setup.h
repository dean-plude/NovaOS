/*
 * setup.h — the installation media NovaOS runs from
 *
 * The installation files are the bootloader (\EFI\BOOT\BOOTX64.EFI), the
 * kernel (\EFI\NOVA\kernel.elf, which carries the programs and DLLs) and
 * the files beside it (\EFI\NOVA\Files: wallpapers, icon sets, pictures;
 * fs/bootfiles.h).  Booted from the installation disc or stick, the
 * bootloader hands the first two over in memory.  Setup, which is a
 * program (userland/programs/setuphost.c), reads them from here through
 * um/um_setup.c and installs NovaOS on a disk.
 */

#pragma once

#include "../include/types.h"
#include "../include/boot_protocol.h"

/* Record the installation media the bootloader passed (early boot) */
void SetupBootInfo(const BootInfo *info);
/* NovaOS is running from its installation media (the ISO on a disc, or
 * written to a USB stick) */
bool SetupIsLive(void);
/* ... and which: "disc" or "USB stick" */
const char *SetupMediaName(void);
bool SetupLiveFromUsb(void);
/* The media's kernel, or its boot loader, in memory: how many bytes (0:
 * not there, NovaOS started from a disk) */
UINT64       SetupMediaSize(bool loader);
const UINT8 *SetupMediaData(bool loader);
