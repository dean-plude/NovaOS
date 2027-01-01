/*
 * ntfs_format.h — making an NTFS volume: fmifs.dll's FormatEx, and Setup
 * (userland/programs/setuphost/), which formats drive C:'s
 */
#pragma once

#include "../../kernel/fs/block.h"

/* Make a new, empty NTFS volume of @sectors at @lba on @dev, labelled
 * @label (UTF-8), with serial number @serial.  It reads nothing but what
 * it wrote. */
bool NtfsFormat(BlockDev *dev, UINT64 lba, UINT64 sectors, const char *label, UINT64 serial);
