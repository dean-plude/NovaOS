/*
 * install.h — how an App Store program is found, recorded and put in its
 * place: what the App Store (novastore.c) and winget.exe do alike.  A path
 * is a full Windows path in a buffer of STORE_PATH bytes.  install.c does
 * it with Win32's calls; this header needs no windows.h.
 */
#pragma once
#include "store_catalog.h"

#define STORE_PATH 260                          /* MAX_PATH */
#define STORE_7ZIP "C:\\Programs\\7-Zip\\7z.exe"

bool exists(const char *path);
bool is_dir(const char *path);
void make_dirs(const char *path);               /* a folder, with those it is in */
bool delete_tree(const char *path);
bool ends_with(const char *s, const char *ext);   /* (any case) */
/* What @path holds from now on: written beside it, then renamed over it */
bool save_file(const char *path, const void *data, size_t len);

/* @a's installed program ("exe", with its '*' and '**' components) */
bool store_program(const StoreApp *a, char *exe);
/* ... or, for a portable one, its download: @exe may be NULL */
bool store_installed(const StoreApp *a, char *exe);

/* What was installed: HKLM\SOFTWARE\NovaOS\WinGet\Packages\<id>, so that
 * "winget list" and "winget upgrade" see what the App Store installed and
 * the App Store sees what winget installed */
typedef struct {
    char id[130], name[130], publisher[130], version[64], source[64], type[16];
    char location[STORE_PATH], arp[300], command[64];
} Record;
bool record_read(const char *id, Record *r);
bool record_write(const Record *r);
void record_delete(const char *id);
void store_record(const StoreApp *a, Record *r);   /* @a installed from the catalog */

/* The command line that has 7-Zip unpack @a's download @file: of a tar.gz
 * or tar.zst the .tar beside it (@tar: its path; "" for the others), which
 * unpacks the same way next */
void store_unpack_command(const StoreApp *a, const char *file, char *cmd, int cap, char *tar);
/* An archive of system files unpacked: into System32 and SysWOW64 */
void move_system_files(const StoreApp *a);
/* An unpacked program keeps its settings beside itself, as ShareX's
 * Portable file says to: its folder is every user's to write */
bool share_folder(const char *dir);
/* The program's "path" folder in the system Path, or out of it again:
 * 1 changed, 0 it was so already, -1 the Path is no short text or is full */
int  system_path(const StoreApp *a, bool add);
