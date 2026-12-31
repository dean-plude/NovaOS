/*
 * iconset.h — icon sets: the desktop's app, folder and file icons as files
 *
 * An icon set is a folder of C:\Windows\Web\Icons holding .ico (or .png)
 * files named after the icons they replace (appinfo.c): terminal.ico,
 * folder-documents.ico, this-pc.ico, ...  NovaOS ships "Beam" beside the
 * kernel (\EFI\NOVA\Files, fs/bootfiles.h), never inside it; a user adds
 * more from Settings > Personalization (userland/programs/novasettings.c),
 * which copies a folder of such files there.  An icon the chosen set has no file for, and every icon
 * under "Built-in", is drawn by apps.c as before.  The choice is the
 * IconSet value of PERSONALIZE_KEY (wm/wallpaper.h).
 */

#pragma once

#include "apps.h"

#define ICONSET_DIR "\\Windows\\Web\\Icons"

/* At startup: load the saved choice */
void IconSetInit(void);
/* Choose set @name ("" built in), load its icons and remember it; false:
 * no folder has a name that long.  The file-system lock held. */
bool IconSetChoose(const char *name);
