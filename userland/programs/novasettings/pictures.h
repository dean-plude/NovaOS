/*
 * pictures.h — Personalization's pictures and icon sets, and the pictures
 *              Accounts offers (pictures.c)
 *
 * The lists are read again every three seconds (PicturesTick), and
 * pictures are decoded on a thread of their own.
 */
#pragma once

#include <novaui.h>

typedef char PicPath[UI_PATH_MAX];

#define PICS_MAX  64
#define SETS_MAX  32
#define CANDS_MAX 16

typedef struct { PicPath *path; int n; } PicList;

const PicList *Wallpapers(void);         /* the PNGs in C:\Windows\Web\Wallpaper, by name */
const PicList *WallpaperCandidates(void);/* PNGs in the user's folders that are not there yet */
const PicList *IconSets(void);           /* the icon sets in C:\Windows\Web\Icons */
const PicList *IconSetCandidates(void);  /* folders of icons in the user's folders that are not there yet */
void PicturesOpened(void);               /* a page that shows them opened: read them again */
bool PicturesTick(void);                 /* true when a list changed or a thumbnail is ready */

/* Copied to their folder: the new path, or false */
bool WallpaperInstall(const char *from, char *path, int cap);
bool IconSetInstall(const char *from, char *path, int cap);

/* The picture at @path filling @r; false while it is not decoded (or cannot be) */
bool DrawThumb(const char *path, GdiRect r);
/* App @id's icon in set @dir (NULL: built in) */
void DrawSetIcon(const char *dir, AppId id, int x, int y, int size);
