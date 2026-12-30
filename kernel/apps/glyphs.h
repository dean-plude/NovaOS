/*
 * glyphs.h — the built-in icon style, and what kinds of file there are
 *
 * Like ui.h, compiled for the kernel's desktop and apps and for novaui.dll
 * until those have left the kernel (docs/design/small-kernel.md).
 */

#pragma once

#include "../include/types.h"
#include "../gdi/gdi.h"
#include "../gdi/icon.h"

/* Single-colour line glyphs (sidebars, toolbars, the tray), in the same
 * line weight as the app icons */
typedef enum {
    GL_PC, GL_DOCUMENTS, GL_DOWNLOADS, GL_PICTURES, GL_PERSON, GL_CODE, GL_WINDOWS,
    GL_FOLDER, GL_FILE, GL_PLUS, GL_SEARCH, GL_NETWORK, GL_NETWORK_OFF, GL_CHEVRON,
    GL_BACK, GL_UP, GL_NOVA, GL_GEAR, GL_POWER, GL_SPEAKER, GL_PRINTER, GL_SHIELD, GL_BLUETOOTH,
} Glyph;
void AppDrawGlyph(Glyph g, int x, int y, int size, GdiColor c);

/* Special folders (C:\Documents, ...) show their purpose on the folder */
typedef enum { FOLDER_PLAIN, FOLDER_DOCUMENTS, FOLDER_DOWNLOADS, FOLDER_PICTURES,
               FOLDER_PROJECTS } FolderKind;
void AppDrawFolderKindIcon(FolderKind k, int x, int y, int size);
void AppDrawFolderIcon(int x, int y, int size);
void AppDrawFileIcon(int x, int y, int size);
void AppDrawPcIcon(int x, int y, int size);          /* "This PC" */
/* A tile with the program's initial, in a colour picked from its name */
void AppDrawProgramTile(const char *name, int x, int y, int size);

/* The icon set's image for each of these, or NULL to draw the built-in one
 * (iconset.c in the kernel, novaui's shell.c) */
GdiIcon *IconSetFile(void);
GdiIcon *IconSetPc(void);
GdiIcon *IconSetFolder(FolderKind k);

/* A file's type, by its name */
typedef enum { FT_OTHER, FT_TEXT, FT_ICON, FT_PNG, FT_EXE, FT_DLL, FT_CURSOR, FT_MSI, FT_APPX, FT_LINK } FileType;
FileType FileTypeOf(const char *name);
const char *FileTypeText(const char *name, bool dir);    /* "Text Document" */
bool FileHasExt(const char *name, const char *ext);      /* case-insensitive */
void AppFormatSize(UINT64 bytes, char *buf, int cap);    /* "1.2 KB" */
