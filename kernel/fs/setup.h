/*
 * setup.h — installing NovaOS on a disk
 *
 * The installation files are the bootloader (\EFI\BOOT\BOOTX64.EFI), the
 * kernel (\EFI\NOVA\kernel.elf, which carries the programs and DLLs) and
 * the files beside it (\EFI\NOVA\Files: wallpapers, icon sets, pictures;
 * fs/bootfiles.h), which are copied from drive C:.
 * Booted from the installation disc, the bootloader hands them over in
 * memory; on an installed system they are read from the disk NovaOS
 * booted from.  Installing erases the chosen disk and gives it a GPT with
 * two partitions:
 *
 *   1. EFI System Partition, FAT32 "NOVA_EFI", at least 128 MiB: boot files and a staged update
 *   2. Basic data, NTFS (or FAT32) "NOVADATA", the rest: drive C: is saved
 *      here (on NTFS with its files' security descriptors)
 *
 * The firmware finds \EFI\BOOT\BOOTX64.EFI on the ESP by itself, so no
 * boot entry needs to be written.
 *
 * Or, beside the systems already on a GPT disk (Windows), the same two
 * partitions go into the disk's largest free space and every partition
 * already there is left as it is: NovaOS gets an ESP of its own rather
 * than writing into Windows' (docs/design/installer.md).  When the free
 * space is too small, Windows' NTFS volume is shrunk first to make room
 * (fs/ntfs.c NtfsShrink).  On a disk NovaOS is already on, a reinstall
 * formats only its ESP again and keeps NOVADATA (drive C:, C:\Users).
 */

#pragma once

#include "../include/types.h"
#include "../include/boot_protocol.h"
#include "setupapi.h"

/* Record the installation media the bootloader passed (early boot) */
void SetupBootInfo(const BootInfo *info);
/* NovaOS is running from its installation media (the ISO on a disc, or
 * written to a USB stick) */
bool SetupIsLive(void);
/* ... and which: "disc" or "USB stick" */
const char *SetupMediaName(void);
bool SetupLiveFromUsb(void);

/* The free space NovaOS needs beside other systems: its ESP (the system
 * twice, for a staged update, and the boot files) and 512 MiB for drive C: */
UINT64 SetupBesideBytes(void);

/* The disks NovaOS could be installed on; returns how many (<= max) */
int SetupListDisks(SetupDisk *out, int max);

/* Start installing on @disk, one SetupListDisks gave, in the background,
 * @how, with a new drive C: on NTFS (the installed system mounts it in
 * place); false if one is running or that disk has gone */
bool SetupStart(const SetupDisk *disk, SetupHow how);

void SetupGetStatus(SetupStatus *out);
