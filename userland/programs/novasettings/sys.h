/*
 * sys.h — what Settings (programs/novasettings.c) reads and changes on this
 * PC.  sys.c does it with the calls other programs use (user32's display
 * modes, the registry, netapi32's accounts, the network stack's and the
 * firewall's), and novasys.h's for what Windows has no function for;
 * radio.c does Wi-Fi and Bluetooth, whose scans and connections take
 * seconds, on threads.  Text is UTF-8.  welcome/system.h (time zones and
 * keyboard layouts) is compiled in too.
 */
#pragma once
#include <stdbool.h>
#include <novasys.h>
#include <novanet.h>
#include <novawlan.h>
#include <novafw.h>

typedef unsigned long long U64;

/* This PC */
void SysInfo(NovaSysInfo *out);                /* asked again at most once a second */
bool SysIsAdmin(void);                         /* this program may change the machine */
void SysCpuName(char *out, int cap);
void SysUptime(char *out, int cap);            /* "1h 02m 05s" */
void SysMemory(U64 *total, U64 *used);         /* bytes */
void SysDisk(NovaSysDisk *out);
bool SysReset(void);                           /* the next start resets this PC; false: nothing to reset, or not allowed */
void SysRestart(void);
bool SysRestartMenu(void);                     /* ... into Advanced startup; false: no boot loader of NovaOS's */

/* NovaOS's updater */
void SysUpdate(NovaSysUpdate *out);
bool SysUpdateCheck(void);
bool SysUpdateInstall(void);

/* Programs.  @args may be ""; one with a console shows none */
bool  SysRun(const char *exe, const char *args);
/* The same as administrator (UAC asks when this program is not one), to
 * wait for: NULL if it did not start */
void *SysRunAdmin(const char *exe, const char *args);
bool  SysRunDone(void *run, unsigned *code);   /* ended (and let go of); its exit code */

/* The registry: HKEY_CURRENT_USER (@user) or HKEY_LOCAL_MACHINE */
bool SysRegKey(bool user, const char *key, int i, char *name, int cap);     /* the i'th key under @key */
bool SysRegHas(bool user, const char *key);
bool SysRegText(bool user, const char *key, const char *name, char *out, int cap);
bool SysRegNumber(bool user, const char *key, const char *name, unsigned *out);
bool SysRegSetText(bool user, const char *key, const char *name, const char *value);
bool SysRegSetNumber(bool user, const char *key, const char *name, unsigned value);
bool SysRegDelete(bool user, const char *key, const char *name);            /* a value */
bool SysRegDeleteKey(bool user, const char *key);                           /* a key and all under it */

/* Displays, the main one first; places and sizes in logical pixels */
typedef struct { int x, y, w, h, scale, dpi; } SysMonitor;
int  SysMonitors(void);
bool SysMonitorAt(int i, SysMonitor *out);
bool SysHeadMode(int i, int n, int *w, int *h);            /* its n'th mode; n -1: the one it shows */
int  SysHeadModes(int i);
bool SysSetHeadMode(int i, int w, int h);                  /* (and the other Set functions) kept from then on */
bool SysSetHeadPlace(int i, int x, int y);
bool SysSetHeadDpi(int i, int dpi);

/* Sound devices */
#define SYS_SOUND_MAX 8
typedef struct { unsigned id, volume; bool is_default, mute; char name[96]; } SysSound;   /* volume: 0..65536 */
int  SysSounds(bool capture, SysSound out[SYS_SOUND_MAX]);
void SysSoundVolume(bool capture, unsigned id, unsigned volume);
void SysSoundDefault(bool capture, unsigned id);

/* Accounts */
#define SYS_NAME_MAX     20
#define SYS_PASSWORD_MAX 256
#define SYS_ACCOUNTS_MAX 16
typedef struct {
    unsigned rid;
    bool admin, disabled, password;            /* password: it has one */
    char name[SYS_NAME_MAX + 1], full[64], profile[96];
} SysAccount;
int      SysAccounts(SysAccount out[SYS_ACCOUNTS_MAX]);
bool     SysAccountGet(unsigned rid, SysAccount *out);
unsigned SysAccountMe(void);                   /* who is signed in at the screen */
bool     SysAccountSignedIn(unsigned rid);
/* Each returns 0 or an NTSTATUS */
unsigned SysAccountAdd(const char *name, const char *password, bool admin);
unsigned SysAccountSetAdmin(const SysAccount *a, bool admin);
unsigned SysAccountPassword(unsigned rid, const char *now, const char *to);
unsigned SysAccountRemove(unsigned rid);       /* and its files */
unsigned SysAccountSetPicture(unsigned rid, const char *path);              /* "": none */
bool     SysAccountPicture(unsigned rid, char *path, int cap);

/* The network */
void SysAdapter(NovaAdapter *out);
void SysNetConfig(NovaNetConfig *out);
/* 0; 1: c->err says why not; -1: not allowed */
int  SysSetNetConfig(NovaNetConfig *c);
void SysIp6Text(const unsigned char addr[16], char *out, int cap);
unsigned SysFirewall(unsigned op, void *request, long long *result);        /* novafw.h's NOVAFWC_*: 0 or an HRESULT */

/* The desktop's choices */
bool SysSetTheme(unsigned theme);              /* kernel/wm/themes.h */
bool SysSetPicture(const char *path);
bool SysSetIconSet(const char *name);

/* A thread of its own; false: it could not start */
bool SysThread(void (*fn)(void *), void *arg);

/* -- radio.c -- */
/* Wi-Fi: the first adapter.  The info is as of when no job runs */
bool SysWlan(NovaWlanIf *out);
/* One at a time: false if one runs.  @ssid NULL: disconnect */
bool SysWlanScan(void);
bool SysWlanConnect(const NovaWlanConnect *c);
bool SysWlanDisconnect(void);
/* The scan or connection ended: what NOVAWLAN_* or how many networks (into
 * SysWlanFound) it came to */
bool SysWlanDone(int *result);
const NovaWlanBss *SysWlanFound(void);

/* Bluetooth: the first radio, through bthprops.cpl's functions */
typedef struct { char name[64], addr[18]; bool discoverable; } SysBthRadio;
typedef struct { U64 addr; char name[64]; unsigned cod; bool paired, connected, hid, audio; } SysBthDevice;
bool SysBluetooth(SysBthRadio *out);
int  SysBthDevices(SysBthDevice *out, int max);            /* the paired ones first */
enum { SYS_BTH_SCAN = 1, SYS_BTH_PAIR, SYS_BTH_REMOVE };
bool SysBthStart(int job, U64 addr);                       /* false: one runs already */
bool SysBthDone(unsigned *error, unsigned *found);         /* error: 0 or a Windows error code */
