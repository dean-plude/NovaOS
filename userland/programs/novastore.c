/*
 * novastore.exe — App Store: a catalog of open-source Windows programs that
 * NovaOS downloads to C:\Downloads and runs unmodified.
 *
 *   novastore                      the window (a second start brings it forward)
 *   novastore /quiet               the window behind the active one (store.exe)
 *   novastore /do install NAME     the window, then NAME's button (also: update,
 *                                  remove), as an administrator's
 *
 * The catalog is read from JSON (name, publisher, download URL, and where the
 * installed program ends up).  "Get" fetches the installer over HTTPS
 * (novastore/sys.c), following redirects to signed download URLs and trying
 * again (from the catalog's address) after a failure that may pass: a
 * timeout, a dropped connection, a 5xx or 429 answer.  "Install" runs the
 * downloaded installer; "Open" starts the program once its executable
 * exists under C:\Programs.
 *
 * The window: a sidebar (a search box, Home, the categories, My apps,
 * Updates, Experimental) and one scrolling page beside it.  Home
 * is a shop front: a featured game, then shelves of games and everyday
 * apps that work, by the nightly app tests' ratings (the badges).  A
 * category, a search and My apps are lists of rows; a click on a row or a
 * card opens the app's own page.  Programs rated Bronze or Borked stay
 * off the shelves and the categories: they are on Experimental.  Every
 * page scrolls with the built-in apps' scroll bar (UiScroll, as File
 * Explorer's).  The Updates page lists the installed apps the catalog has
 * a newer version of (each row's Update); NovaOS itself updates from
 * Settings' NovaOS Update page (novasettings/update.c).
 *
 * Runtimes (Mesa 3D, DXVK, .NET...) have no page of their own: a program's
 * "requires" names them, and Get or Install first fetches and installs
 * what is missing, one after another (the queue), then does its own part.
 *
 * The desktop starts an administrator's App Store with the administrator's
 * own token, so it installs without asking.  A standard user's looks and
 * downloads; to install, update or remove it starts itself again as
 * administrator (UAC asks for one's password).  What it opens runs with
 * the user's ordinary rights: the desktop starts it (UiOpen).  store.exe
 * passes the Terminal's "store ..." commands on to the window (command()).
 */

#include <novaui.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "appstore/install.h"
#include "novastore/sys.h"
#include "novastore/ask.h"

/* The sidebar's pages, in its order */
enum { PG_HOME, PG_GAMES, PG_GRAPHICS, PG_MEDIA, PG_OFFICE, PG_INTERNET, PG_DEVELOPER, PG_UTILITIES,
       PG_MYAPPS, PG_UPDATES, PG_EXPERIMENTAL, PG_COUNT };

static const char *g_page_name[PG_COUNT] = {
    "Home", "Games", "Photo and design", "Music and video", "Office", "Internet", "Developer tools", "Utilities",
    "My apps", "Updates", "Experimental",
};
/* A category page's catalog category (StoreApp.category), else 0 */
static const int g_page_cat[PG_COUNT] = {
    0, SC_GAMES, SC_GRAPHICS, SC_MEDIA, SC_OFFICE, SC_INTERNET, SC_DEVELOPER, SC_UTILITIES, 0, 0, 0,
};
static const char *g_cat_label[] = { "", "Utilities", "Internet", "Music and video", "Photo and design", "Office",
                                     "Developer tools", "Runtime", "Games" };

static StoreCatalog *g_store_catalog;
static StoreBadges *g_store_badges;        /* the nightly corpus's verdicts, or NULL */
static bool g_badges_own;                  /* they come from the schema 2 catalog (store_badges_of) */
#define g_catalog (g_store_catalog->apps)
#define N_APPS (g_store_catalog ? g_store_catalog->count : 0)

/* What this PC has of each program, as last looked (look(): asking the
 * file system for every row at every paint would be slow) */
typedef struct {
    bool installed;                /* its program is there (StoreApp.exe) */
    bool downloaded;               /* its file is in C:\Downloads */
    char have[64];                 /* the version on record, or "" */
} There;
static There g_there[STORE_MAX_APPS];

/* -----------------------------------------------------------------------
 * State
 * ----------------------------------------------------------------------- */
enum { DL_NONE, DL_FETCH, DL_RETRY };

#define DL_ATTEMPTS 3              /* tries per download before "Failed" */

/* What a point of the window is on */
enum { HIT_NONE, HIT_BTN /* an app's button */, HIT_APP /* its row or card: opens its page */, HIT_NAV,
       HIT_REFRESH, HIT_BACK, HIT_REMOVE /* an app page's Remove */ };
typedef struct { int kind, i; } Hit;

/* A refresh's steps: the nightly run's catalog-2.json (from the default
 * channel), else catalog.json (or catalog-url.txt's), then for a schema 1
 * list the nightly badges */
enum { CAT_NIGHTLY, CAT_LIST, CAT_BADGES };

#define QUERY_MAX 40

typedef struct {
    int     page;                  /* the sidebar's selection (PG_*) */
    char    query[QUERY_MAX + 1];  /* the search box: when not empty, the page lists what matches */
    int     detail;                /* catalog index of the app page shown, or -1 */
    int     back_pos;              /* where the page under the app page was scrolled */
    UiScroll bar;                  /* the page's scroll bar: pixels down */
    int     logged[8];             /* the view last logged (log_view) */
    Hit     down;                  /* what the mouse button went down on */
    char    todo[128];             /* /do: the command for the first tick */
    bool    closing;               /* "store close": at the next tick */
    int     looked;                /* the next program to look at again (look_on) */
    /* the one download in flight */
    int     dl;                    /* catalog index, or -1 */
    int     phase;                 /* DL_* */
    void   *op;                    /* its fetch */
    unsigned long long got, shown; /* bytes here, and in the progress text */
    int     attempt;               /* 1..DL_ATTEMPTS */
    UINT64  retry_at;              /* DL_RETRY: when (UiTicks) */
    char    msg[STORE_MAX_APPS][72];       /* per-app status line */
    bool    bad[STORE_MAX_APPS];           /* the status line reports a failure */
    /* 7-Zip unpacking an archive */
    void   *unpack;
    int     unpack_i;              /* catalog index, or -1 */
    char    tar[STORE_PATH];       /* a .tar.gz's .tar: unpacked next, then deleted */
    bool    tar_layer;             /* 7-Zip is taking the .gz layer off */
    /* installers the Store started, until they end (setup_tick) */
    void   *setup[STORE_MAX_APPS];
    /* the queue: what a program needs, installed one by one before the
     * program itself is fetched (or installed, after Install) */
    int     q[STORE_QUEUE_MAX];    /* catalog indices, the program last */
    int     qn, qpos;              /* 0: no queue */
    bool    q_install;             /* the program's own step is Install, not Get */
    bool    q_wait;                /* q[qpos] is being installed */
    /* My apps: Update fetches the catalog's newer version and installs it
     * over the old one; Remove runs winget uninstall */
    bool    updating[STORE_MAX_APPS];
    void   *remover;               /* winget.exe removing remove_i */
    int     remove_i;
    void   *catalog_op;            /* the refresh's fetch */
    int     catalog_stage;         /* CAT_*: what it is fetching */
    char    catalog_msg[96];
    /* the badges' pictures (media_next): one fetch at a time */
    void   *media_op;
    int     media_i, media_kind;   /* the badge and which picture (0 icon, 1 screenshot) */
    bool    media_want;            /* look for a picture to fetch at the next tick */
    bool    media_pruned;          /* pictures no badge names were deleted */
    UINT8   media_failed[STORE_MAX_APPS];  /* bit 1 << kind: that fetch failed; not again until new badges */
} Store;

static bool setup_running(const Store *s);

#define SIDE_W   200
#define HEAD_H   56
#define ROW_H    84
#define BTN_W    92
#define BTN_H    30
#define TILE     48

/* Ask this PC about program @i again; true: something changed */
static bool look(int i)
{
    const StoreApp *a = &g_catalog[i];
    There now = { 0 }, *was = &g_there[i];
    char path[STORE_PATH], id[130];
    Record r;
    now.installed = store_program(a, path);
    snprintf(path, sizeof(path), "C:\\Downloads\\%s", a->file);
    now.downloaded = exists(path) && !is_dir(path);
    store_app_id(a, id, sizeof(id));
    if ((now.installed || now.downloaded) && record_read(id, &r)) snprintf(now.have, sizeof(now.have), "%s", r.version);
    if (now.installed == was->installed && now.downloaded == was->downloaded && !strcmp(now.have, was->have)) return false;
    *was = now;
    return true;
}
static void look_all(void) { for (int i = 0; i < N_APPS; i++) look(i); }
/* Each tick a few more, so that what other programs install or delete
 * shows within a few seconds */
static bool look_on(Store *s)
{
    bool changed = false;
    for (int k = 0; k < 4 && k < N_APPS; k++) {
        if (s->looked >= N_APPS) s->looked = 0;
        if (look(s->looked++)) changed = true;
    }
    return changed;
}
static const There *there(const StoreApp *a) { return &g_there[a - g_catalog]; }

/* -----------------------------------------------------------------------
 * Pictures: each badge's icon and screenshot, fetched from beside the
 * badges once (their names carry their content's hash) into the App
 * Store's folder's Media and decoded when first drawn
 * ----------------------------------------------------------------------- */
static GdiIcon *g_pic[STORE_MAX_APPS][2];   /* by badge index: icon, screenshot */
static UINT8 g_pic_tried[STORE_MAX_APPS];   /* bit 1 << kind: decoded (or found missing) */

/* Forget the decoded pictures (the badges changed, or the window closed) */
static void pics_forget(void)
{
    for (int i = 0; i < STORE_MAX_APPS; i++)
        for (int k = 0; k < 2; k++) { if (g_pic[i][k]) IconFree(g_pic[i][k]); g_pic[i][k] = NULL; }
    memset(g_pic_tried, 0, sizeof(g_pic_tried));
}
static const char *pic_path(const StoreBadge *b, int kind) { return kind ? b->shot : b->icon; }
/* The cached file's name: the path with '/' as '-' ("Media\icons-krita.0a1b2c3d4e.png") */
static void pic_name(const char *path, char *out, size_t cap)
{
    snprintf(out, cap, "Media\\%s", path);
    for (; *out; out++) if (*out == '/') *out = '-';
}
/* @a's icon (kind 0) or screenshot (1), or NULL: the letter tile and colour stay */
static GdiIcon *app_pic(const StoreApp *a, int kind)
{
    const StoreBadge *b = store_badge(g_store_badges, a->name);
    const char *path = b ? pic_path(b, kind) : NULL;
    if (!path) return NULL;
    int i = (int)(b - g_store_badges->badges);
    if (!(g_pic_tried[i] & (1u << kind))) {
        char name[136];
        unsigned len;
        g_pic_tried[i] |= (UINT8)(1u << kind);
        pic_name(path, name, sizeof(name));
        char *png = SysLoad(name, STORE_MEDIA_MAX, &len);
        if (png) g_pic[i][kind] = IconFromPng(png, len);
        free(png);
    }
    return g_pic[i][kind];
}

/* New badges: their pictures are looked for (and fetched) afresh */
static void media_reset(Store *s)
{
    FetchEnd(s->media_op);                  /* (of the badges before) */
    s->media_op = NULL;
    pics_forget();
    memset(s->media_failed, 0, sizeof(s->media_failed));
    s->media_pruned = false;
    s->media_want = true;
}

/* -----------------------------------------------------------------------
 * The catalog
 * ----------------------------------------------------------------------- */
static void log_badges(const char *date, const char *commit)
{
    UiLog("[STORE] Badges: %d nightly results of %s (%s)\n", g_store_badges->count, date, commit);
}

/* The badges the last refresh saved: the App Store shows them offline too */
static void badges_load(void)
{
    unsigned len;
    char *f = SysLoad("badges.json", STORE_BADGES_MAX, &len);
    if (!f) return;
    StoreBadges *b = store_badges_parse(f, len);
    free(f);
    if (!b) { UiLog("[STORE] Badges: badges.json is invalid\n"); return; }
    free(g_store_badges); g_store_badges = b; g_badges_own = false;
    log_badges(b->date, b->commit);
}

/* Show catalog @c: a schema 2 catalog carries its own badges; with a schema
 * 1 list the badges.json the last refresh saved stays (or is read again
 * when the badges came from the catalog going away) */
static void catalog_use(Store *s, StoreCatalog *c)
{
    if (c->schema == 2) {
        free(g_store_badges);
        g_store_badges = store_badges_of(c); g_badges_own = g_store_badges != NULL;
        media_reset(s);
        if (g_store_badges) log_badges(c->date, c->commit);
    } else if (g_badges_own || !g_store_badges) {
        if (g_badges_own) { free(g_store_badges); g_store_badges = NULL; g_badges_own = false; }
        badges_load();
        media_reset(s);
    }
    free(g_store_catalog); g_store_catalog = c;
    memset(g_there, 0, sizeof(g_there));
    look_all();
}

/* Read the independently persisted catalog: the nightly run's (schema 2),
 * else the last list refreshed, else the image's copy, an offline fallback */
static bool catalog_load(Store *s)
{
    static const char *const names[] = { "catalog-2.json", "catalog.json", "default-catalog.json" };
    static const char *const msgs[] = { "Using nightly catalog", "Using saved catalog", "Using offline catalog" };
    for (int i = 0; i < 3; i++) {
        unsigned len;
        char *f = SysLoad(names[i], STORE_JSON_MAX, &len);
        StoreCatalog *c = f ? store_catalog_parse(f, len) : NULL;
        free(f);
        if (!c) continue;
        if (!g_badges_own) { free(g_store_badges); g_store_badges = NULL; }  /* (read afresh) */
        catalog_use(s, c);
        strcpy(s->catalog_msg, msgs[i]);
        UiLog("[STORE] Catalog: loaded %d apps from %s\n", N_APPS, names[i]);
        return true;
    }
    strcpy(s->catalog_msg, "No valid catalog; refresh");
    return false;
}

static void catalog_end(Store *s, const char *msg)
{
    FetchEnd(s->catalog_op);
    s->catalog_op = NULL;
    snprintf(s->catalog_msg, sizeof(s->catalog_msg), "%s", msg);
    UiLog("[STORE] Catalog: %s\n", s->catalog_msg);
}
/* A failed step: without the nightly catalog the list comes from the
 * channel; during the badges fetch the new list is already in use */
static void catalog_step(Store *s, int stage, const char *url);
static void catalog_fail(Store *s, const char *msg)
{
    if (s->catalog_stage == CAT_NIGHTLY) {
        UiLog("[STORE] Catalog: no nightly catalog; trying %s\n", STORE_CHANNEL);
        catalog_step(s, CAT_LIST, STORE_CHANNEL);
        return;
    }
    catalog_end(s, s->catalog_stage == CAT_BADGES ? "Catalog updated; badges kept" : msg);
}
/* Start the refresh's step @stage from @url */
static void catalog_step(Store *s, int stage, const char *url)
{
    FetchEnd(s->catalog_op);
    s->catalog_stage = stage;
    s->catalog_op = FetchStart(url, NULL, stage == CAT_BADGES ? STORE_BADGES_MAX : STORE_JSON_MAX);
    if (!s->catalog_op) catalog_fail(s, "Out of memory; keeping catalog");
}
static void catalog_refresh(Store *s)
{
    if (s->catalog_op) return;
    if (s->dl >= 0 || s->unpack || s->qn || setup_running(s)) { catalog_end(s, "Finish the app operation first"); return; }
    if (!SysOnline()) { catalog_end(s, "Offline; keeping catalog"); return; }
    const char *url = STORE_CATALOG2_URL;
    int stage = CAT_NIGHTLY;
    unsigned n;
    char *own = SysLoad("catalog-url.txt", 511, &n);
    if (own) {                     /* a channel of one's own: its list, as it is */
        stage = CAT_LIST;
        while (n && (own[n - 1] == '\n' || own[n - 1] == '\r' || own[n - 1] == ' ')) own[--n] = 0;
        url = own;
    } else if (SysHas("catalog-url.txt")) { catalog_end(s, "Invalid catalog URL file"); return; }
    s->down.kind = HIT_NONE;
    if (!sc_url(url)) catalog_end(s, "Catalog URL must use HTTPS");
    else {
        strcpy(s->catalog_msg, "Refreshing catalog...");
        catalog_step(s, stage, url);
    }
    free(own);
}
/* Failed writes or malformed downloads cannot replace the last usable catalog. */
static bool catalog_tick(Store *s)
{
    Fetch f;
    if (!s->catalog_op) return false;
    FetchLook(s->catalog_op, &f);
    if (f.state == FETCH_BUSY) return false;
    if (f.state == FETCH_FAILED || f.status != 200) {
        UiLog("[STORE] Catalog: %s: %s\n", f.host, f.state == FETCH_FAILED ? f.error : "no such file");
        catalog_fail(s, "Refresh failed; keeping catalog");
        return true;
    }
    if (s->catalog_stage == CAT_BADGES) {
        StoreBadges *b = store_badges_parse(f.data, f.len);
        if (!b || !SysSave("badges.json", f.data, f.len)) { free(b); catalog_fail(s, NULL); return true; }
        free(g_store_badges); g_store_badges = b; g_badges_own = false;
        media_reset(s);
        catalog_end(s, "Catalog and badges updated");
        log_badges(b->date, b->commit);
        return true;
    }
    bool nightly = s->catalog_stage == CAT_NIGHTLY;
    StoreCatalog *c = store_catalog_parse(f.data, f.len);
    if (c && nightly && c->schema != 2) { free(c); c = NULL; }
    if (!c) { catalog_fail(s, "Invalid JSON; keeping catalog"); return true; }
    if (!SysSave(nightly ? "catalog-2.json" : "catalog.json", f.data, f.len)) {
        free(c); catalog_fail(s, "Could not save; keeping catalog"); return true;
    }
    if (!nightly) SysDrop("catalog-2.json");       /* the list now shown replaces the nightly one on disk too */
    catalog_use(s, c);
    memset(s->msg, 0, sizeof(s->msg)); memset(s->bad, 0, sizeof(s->bad));
    s->down.kind = HIT_NONE; s->detail = -1; UiScrollTo(&s->bar, 0); memset(s->logged, 0xFF, sizeof(s->logged));
    UiLog("[STORE] Catalog: now %d apps (schema %d)\n", N_APPS, c->schema);
    if (c->schema == 2) {          /* its own badges came with it */
        char m[96];
        if (c->date) snprintf(m, sizeof(m), "Catalog and badges updated (nightly tests of %s)", c->date);
        else strcpy(m, "Catalog updated");
        catalog_end(s, m);
        return true;
    }
    /* then the nightly corpus's badges for it */
    strcpy(s->catalog_msg, "Fetching nightly badges...");
    catalog_step(s, CAT_BADGES, STORE_BADGES_URL);
    return true;
}

/* Does a badge name the cached picture @name? */
static bool media_named(const char *name)
{
    for (int i = 0; i < g_store_badges->count; i++)
        for (int k = 0; k < 2; k++) {
            const char *p = pic_path(&g_store_badges->badges[i], k);
            char file[136];
            if (!p) continue;
            pic_name(p, file, sizeof(file));
            if (!strcmp(file + strlen("Media\\"), name)) return true;
        }
    return false;
}
/* Start fetching the next picture this PC lacks: the open app page's
 * screenshot first, then every icon, then every screenshot */
static void media_next(Store *s)
{
    if (s->media_op || !g_store_badges || !SysOnline()) return;
    int want_i = -1, want_k = 0;
    const StoreBadge *open = s->detail >= 0 && s->detail < N_APPS ? store_badge(g_store_badges, g_catalog[s->detail].name) : NULL;
    for (int pass = 0; pass < 3 && want_i < 0; pass++)
        for (int i = 0; i < g_store_badges->count && want_i < 0; i++) {
            const StoreBadge *b = &g_store_badges->badges[i];
            int k = pass ? pass - 1 : 1;
            char name[136];
            if (!pass && b != open) continue;
            if (!pic_path(b, k) || (s->media_failed[i] & (1u << k))) continue;
            pic_name(pic_path(b, k), name, sizeof(name));
            if (!SysHas(name)) { want_i = i; want_k = k; }
        }
    if (want_i < 0) {
        if (!s->media_pruned) { s->media_pruned = true; SysPrune("Media", media_named); }   /* (older nights') */
        return;
    }
    char url[sizeof(STORE_MEDIA_BASE) + 128];
    snprintf(url, sizeof(url), "%s%s", STORE_MEDIA_BASE, pic_path(&g_store_badges->badges[want_i], want_k));
    s->media_i = want_i; s->media_kind = want_k;
    s->media_op = FetchStart(url, NULL, STORE_MEDIA_MAX);
}
/* The picture fetch's next step; true when the window should be painted again */
static bool media_tick(Store *s)
{
    Fetch f;
    if (!s->media_op) {
        if (s->media_want) { s->media_want = false; media_next(s); }
        return false;
    }
    FetchLook(s->media_op, &f);
    if (f.state == FETCH_BUSY) return false;
    bool ok = false;
    if (s->media_i < g_store_badges->count) {
        const char *path = pic_path(&g_store_badges->badges[s->media_i], s->media_kind);
        char name[136];
        if (path && f.state == FETCH_DONE && f.status == 200 && f.len > 8 && !memcmp(f.data, "\x89PNG\r\n\x1a\n", 8)) {
            pic_name(path, name, sizeof(name));
            ok = SysSave(name, f.data, f.len);
        }
        if (ok) {
            g_pic_tried[s->media_i] &= (UINT8)~(1u << s->media_kind);   /* decode it at the next paint */
            UiLog("[STORE] Picture: %s\n", path);
        } else s->media_failed[s->media_i] |= (UINT8)(1u << s->media_kind);
    }
    FetchEnd(s->media_op);
    s->media_op = NULL;
    s->media_want = true;
    return ok;
}

static void download_path(const StoreApp *a, char path[STORE_PATH])
{
    snprintf(path, STORE_PATH, "C:\\Downloads\\%s", a->file);
}

/* @a was installed (or updated) from the catalog: its record, as winget's
 * own install writes it */
static void record_install(const StoreApp *a)
{
    Record r;
    store_record(a, &r);
    record_write(&r);
}

static void set_msg(Store *s, int i, const char *m)
{
    bool installed = !strncmp(m, "Installed", 9);          /* (an update too) */
    s->bad[i] = !strncmp(m, "Failed", 6) || !strncmp(m, "Could not", 9);
    if (installed) record_install(&g_catalog[i]);
    if (installed || s->bad[i]) s->updating[i] = false;
    if (s->bad[i] || installed || !strncmp(m, "Downloaded", 10) || !strcmp(m, "Removed"))   /* the outcome, for the serial log */
        UiLog("[STORE] %s: %s\n", g_catalog[i].name, m);
    snprintf(s->msg[i], sizeof(s->msg[i]), "%s", m);
    look(i);
}
static void failed_msg(Store *s, int i, const char *m)
{
    set_msg(s, i, m);
    s->bad[i] = true;
}

/* What only an administrator may do (install, update, remove) asked of an
 * App Store without those rights: it starts again as administrator with
 * the same to do, and this one makes room.  True: that is the case */
static bool needs_admin(Store *s, int i, const char *verb)
{
    char args[160];
    if (SysIsAdmin()) return false;
    snprintf(args, sizeof(args), "/do %s %s", verb, g_catalog[i].name);
    if (SysAgainAsAdmin(args)) s->closing = true;
    else failed_msg(s, i, "Could not do that: it needs an administrator");
    return true;
}

/* -----------------------------------------------------------------------
 * Downloading
 * ----------------------------------------------------------------------- */
static void dl_stop(Store *s)
{
    FetchEnd(s->op);
    s->op = NULL;
    s->phase = DL_NONE;
    s->dl = -1;
}

static void dl_fail(Store *s, const char *host, const char *why)
{
    char m[72];
    int i = s->dl;
    UiLog("[STORE] Download of %s from %s (attempt %d of %d) failed: %s\n",
          g_catalog[i].name, host, s->attempt, DL_ATTEMPTS, why);
    snprintf(m, sizeof(m), "Failed: %s", why);
    dl_stop(s);
    set_msg(s, i, m);
}

/* A failure that may pass (the network or the server, not the file):
 * start over from the catalog's address a little later, up to
 * DL_ATTEMPTS times, else fail with @why */
static void dl_retry(Store *s, const char *host, const char *why)
{
    if (s->attempt >= DL_ATTEMPTS) { dl_fail(s, host, why); return; }
    UiLog("[STORE] Download of %s from %s (attempt %d of %d) failed: %s; trying again\n",
          g_catalog[s->dl].name, host, s->attempt, DL_ATTEMPTS, why);
    FetchEnd(s->op);
    s->op = NULL;
    s->phase = DL_RETRY;
    s->retry_at = UiTicks() + (UINT64)s->attempt * 300;     /* 3 s, then 6 s */
    s->attempt++;
    char m[72];
    snprintf(m, sizeof(m), "%s; trying again (%d of %d)...", why, s->attempt, DL_ATTEMPTS);
    set_msg(s, s->dl, m);
}

/* Fetch the catalog's address for the download in hand */
static void dl_begin(Store *s)
{
    char path[STORE_PATH];
    download_path(&g_catalog[s->dl], path);
    make_dirs("C:\\Downloads");
    s->got = s->shown = 0;
    s->phase = DL_FETCH;
    s->op = FetchStart(g_catalog[s->dl].url, path, 0);
    if (!s->op) { dl_fail(s, "this PC", "out of memory"); return; }
    set_msg(s, s->dl, "Downloading...");
}

static void dl_start(Store *s, int i)
{
    if (s->catalog_op) { set_msg(s, i, "Wait for catalog refresh"); return; }
    if (s->dl >= 0) { set_msg(s, i, "Another download is in progress"); return; }
    if (!SysOnline()) { set_msg(s, i, "Failed: no network connection"); return; }
    s->dl = i;
    s->attempt = 1;
    dl_begin(s);
}

static void dl_cancel(Store *s)
{
    int i = s->dl;
    if (i < 0) return;
    dl_stop(s);
    s->updating[i] = false;
    set_msg(s, i, "");
}

static void run_file(Store *s, int i);
static bool unpack_tick(Store *s);
static bool setup_tick(Store *s);
static bool remove_tick(Store *s);
static bool queue_tick(Store *s);

static void dl_done(Store *s, const Fetch *f)
{
    int i = s->dl;
    const StoreApp *a = &g_catalog[i];
    char sz[24], m[72];
    if (f->status != 200) {
        snprintf(m, sizeof(m), "%.40s replied %d", f->host, f->status);
        if (f->status == 408 || f->status == 429 || f->status >= 500) dl_retry(s, f->host, m);
        else dl_fail(s, f->host, m);
        return;
    }
    AppFormatSize(f->got, sz, sizeof(sz));
    snprintf(m, sizeof(m), "Downloaded %s to C:\\Downloads", sz);
    dl_stop(s);
    set_msg(s, i, m);
    if (s->updating[i]) {                           /* an update: installed over the old version at once */
        if (a->kind == KIND_PORTABLE) set_msg(s, i, "Installed");
        else run_file(s, i);
    }
}

/* The download in flight and 7-Zip's unpacking: true if a row changed */
static bool dl_tick(Store *s)
{
    bool changed = unpack_tick(s);
    if (setup_tick(s)) changed = true;
    if (s->dl < 0) return changed;
    if (s->phase == DL_RETRY) {
        if (UiTicks() < s->retry_at) return changed;
        dl_begin(s);
        return true;
    }
    Fetch f;
    FetchLook(s->op, &f);
    s->got = f.got;
    if (f.state == FETCH_DONE) { dl_done(s, &f); return true; }
    if (f.state == FETCH_FAILED) {
        char why[72];
        if (strstr(f.error, "name server")) snprintf(why, sizeof(why), "could not find %.50s", f.host);
        else snprintf(why, sizeof(why), "%.71s", f.error);
        (f.again ? dl_retry : dl_fail)(s, f.host, why);
        return true;
    }
    if (f.got - s->shown < 64 * 1024) return changed;   /* progress: refreshed every 64 KB */
    s->shown = f.got;
    char sz[24], m[64];
    AppFormatSize(f.got, sz, sizeof(sz));
    snprintf(m, sizeof(m), "Downloading... %s", sz);
    set_msg(s, s->dl, m);
    return true;
}

/* -----------------------------------------------------------------------
 * Running
 * ----------------------------------------------------------------------- */
/* The machine a PE file is built for (0x8664 x64, 0x14C x86), 0 if not a PE */
static UINT16 pe_machine(const char *path)
{
    static UINT8 d[64 * 1024];                      /* (the headers are at its start) */
    int n = UiFileRead(path, d, sizeof(d), NULL);
    if (n < 0x40 || d[0] != 'M' || d[1] != 'Z') return 0;
    UINT32 pe = (UINT32)(d[0x3C] | d[0x3D] << 8 | d[0x3E] << 16 | (UINT32)d[0x3F] << 24);
    if (pe > (UINT32)n - 6 || memcmp(d + pe, "PE\0\0", 4)) return 0;
    return (UINT16)(d[pe + 4] | d[pe + 5] << 8);
}
static bool runs_here(const char *path)
{
    UINT16 m = pe_machine(path);                    /* 64-bit, or 32-bit (WoW64) */
    return m == 0x8664 || m == 0x14C;
}

/* Start a downloaded installer; setup_tick() reports how it ended */
static void spawn(Store *s, int i, const char *exe, const char *cmdline)
{
    char why[80], m[96];
    void *p = SysStart(exe, cmdline, "C:\\Downloads", false, why, sizeof(why));
    if (!p) {
        snprintf(m, sizeof(m), "Could not start: %s", why);
        failed_msg(s, i, m);
        return;
    }
    s->setup[i] = p;
    set_msg(s, i, "Installing...");
}

static bool setup_running(const Store *s)
{
    for (int i = 0; i < STORE_MAX_APPS; i++)
        if (s->setup[i]) return true;
    return false;
}

/* An installer the Store started ended: did it install the program?  A
 * setup's exit code alone does not say (a cancelled wizard exits 0, and
 * vc_redist 3010 when it wants a restart), so the program's file decides
 * when the catalog names one; the outcome goes to the serial log, as an
 * unpack's does */
static bool setup_tick(Store *s)
{
    bool changed = false;
    for (int i = 0; i < N_APPS && i < STORE_MAX_APPS; i++) {
        unsigned status = 0;
        char why[96], m[96], exe[STORE_PATH];
        if (!s->setup[i] || !SysEnded(s->setup[i], &status, why, sizeof(why))) continue;
        s->setup[i] = NULL;
        changed = true;
        const StoreApp *a = &g_catalog[i];
        if (a->exe ? store_program(a, exe) : (status == 0 || status == 3010 || status == 1641)) {
            set_msg(s, i, "Installed");
        } else if (why[0]) {
            snprintf(m, sizeof(m), "Could not install: setup %s", why);
            failed_msg(s, i, m);
        } else if (status) {
            snprintf(m, sizeof(m), "Could not install: setup stopped with code %u", status);
            failed_msg(s, i, m);
        } else {
            UiLog("[STORE] %s: Setup closed without installing it\n", a->name);
            set_msg(s, i, "Setup closed without installing it");
        }
    }
    return changed;
}

/* Unpack an archive (or a 7-Zip self-extracting installer) into
 * C:\Programs\<dest> with 7-Zip's command-line program */
static void unpack(Store *s, int i, const char *file)
{
    if (s->unpack) { set_msg(s, i, "Another download is being unpacked"); return; }
    if (!exists(STORE_7ZIP)) { failed_msg(s, i, "Could not unpack: get 7-Zip first (Utilities)"); return; }
    char cmd[1200], why[80], m[96], tar[STORE_PATH];
    store_unpack_command(&g_catalog[i], file, cmd, sizeof(cmd), tar);
    s->tar_layer = tar[0] != 0;                             /* 7-Zip takes one layer at a time */
    if (s->tar_layer) strcpy(s->tar, tar);
    s->unpack = SysStart(STORE_7ZIP, cmd, "C:\\Downloads", true, why, sizeof(why));
    if (!s->unpack) {
        snprintf(m, sizeof(m), "Could not start 7-Zip: %s", why);
        failed_msg(s, i, m);
        return;
    }
    s->unpack_i = i;
    set_msg(s, i, "Unpacking with 7-Zip...");
}

static void drop_tar(Store *s)
{
    if (s->tar[0]) delete_tree(s->tar);
    s->tar[0] = 0;
    s->tar_layer = false;
}

/* A running unpack finished: did it produce the program? */
static bool unpack_tick(Store *s)
{
    unsigned status = 0;
    char why[96], m[96], path[STORE_PATH];
    if (!s->unpack || !SysEnded(s->unpack, &status, why, sizeof(why))) return false;
    s->unpack = NULL;
    int i = s->unpack_i;
    s->unpack_i = -1;
    const StoreApp *a = &g_catalog[i];
    if (s->tar_layer && status == 0 && exists(s->tar)) {    /* the .gz layer is off: now the .tar */
        unpack(s, i, s->tar);
        if (!s->unpack) drop_tar(s);                        /* (unpack() said why) */
        return true;
    }
    drop_tar(s);
    if (a->system && status == 0) move_system_files(a);
    /* 7-Zip's exit codes: 0 done, 1 warnings, 2 and up a file it could not
     * write (Firefox's xul.dll with memory short: the program is there but
     * cut off) */
    if (status <= 1 && (store_program(a, path) || (!a->exe && status == 0))) {
        snprintf(m, sizeof(m), a->system ? "Installed in C:\\Windows\\System32" : "Installed in C:\\Programs\\%s", a->dest);
        snprintf(path, sizeof(path), "C:\\Programs\\%s", a->dest);
        if (!a->system) share_folder(path);
        int put = system_path(a, true);
        if (put > 0) UiLog("[STORE] Added C:\\Programs\\%s to the system Path\n", a->path);
        else if (put < 0) UiLog("[STORE] Left the system Path as it is: no room for C:\\Programs\\%s\n", a->path);
        set_msg(s, i, m);
    } else {
        if (why[0]) snprintf(m, sizeof(m), "Could not unpack: 7-Zip %s", why);
        else        snprintf(m, sizeof(m), "Could not unpack: 7-Zip stopped with code %u", status);
        failed_msg(s, i, m);
    }
    return true;
}

/* Install a downloaded file: 64-bit installers run, .msi packages go to
 * Windows Installer, archives are unpacked */
static void run_file(Store *s, int i)
{
    char path[STORE_PATH], cmd[STORE_PATH + 32];
    const StoreApp *a = &g_catalog[i];
    download_path(a, path);
    if (needs_admin(s, i, "install")) return;
    if (!exists(path)) { failed_msg(s, i, "Could not install: the download is gone"); return; }
    if (a->kind == KIND_ARCHIVE) { unpack(s, i, path); return; }
    if (ends_with(path, ".msi")) {
        /* (followed to its end as a setup is, so a package without a
         * program file, a runtime such as Wine Mono, is known installed) */
        snprintf(cmd, sizeof(cmd), "msiexec /i \"%s\"", path);
        spawn(s, i, "C:\\Windows\\System32\\msiexec.exe", cmd);
        return;
    }
    if (!runs_here(path)) { failed_msg(s, i, "Could not install: this download is not a Windows program"); return; }
    snprintf(cmd, sizeof(cmd), "\"%s\"", path);
    spawn(s, i, path, cmd);
}

/* -----------------------------------------------------------------------
 * The queue: what a program requires, first
 * ----------------------------------------------------------------------- */
static bool installed(int i) { look(i); return g_there[i].installed; }      /* as it is now */
static bool downloaded(int i) { look(i); return g_there[i].downloaded; }
static bool req_installed(const StoreApp *a) { return installed((int)(a - g_catalog)); }

/* 7-Zip's catalog entry when 7-Zip is missing (the Store unpacks archives
 * with it), else -1 */
static int sevenzip_needed(void)
{
    if (exists(STORE_7ZIP)) return -1;
    for (int i = 0; i < N_APPS; i++)
        if (sc_equal(g_catalog[i].name, "7-Zip")) return i;
    return -1;
}

static int q_app(const Store *s) { return s->qn ? s->q[s->qn - 1] : -1; }

/* The program's status line: which of what it needs is on its way */
static void queue_msg(Store *s)
{
    char m[72];
    snprintf(m, sizeof(m), "Getting %.40s first (%d of %d)...", g_catalog[s->q[s->qpos]].name, s->qpos + 1, s->qn - 1);
    set_msg(s, q_app(s), m);
}

static void queue_clear(Store *s) { s->qn = s->qpos = 0; s->q_wait = false; }

/* A step failed: the program's line says which, and the queue stops */
static void queue_fail(Store *s, int k)
{
    int app = q_app(s);
    char m[72];
    snprintf(m, sizeof(m), "Could not get %.40s, which it needs", g_catalog[k].name);
    queue_clear(s);
    failed_msg(s, app, m);
}

/* Start the queue's next step: fetch or install the next thing the program
 * needs, or once they are all there, the program's own step */
static void queue_step(Store *s)
{
    while (s->qpos < s->qn - 1) {
        int k = s->q[s->qpos];
        if (installed(k)) { s->qpos++; continue; }
        queue_msg(s);
        if (downloaded(k)) {
            run_file(s, k);
            if (s->unpack_i == k || s->setup[k]) { s->q_wait = true; return; }
            if (installed(k)) { s->qpos++; continue; }
            queue_fail(s, k);
            return;
        }
        dl_start(s, k);
        if (s->dl != k) queue_fail(s, k);
        return;
    }
    int app = q_app(s);
    bool install = s->q_install;
    queue_clear(s);
    set_msg(s, app, "");
    if (install) run_file(s, app);
    else dl_start(s, app);
}

/* Each tick: has the step in hand ended? */
static bool queue_tick(Store *s)
{
    if (!s->qn) return false;
    int k = s->q[s->qpos];
    if (s->q_wait) {                                    /* being installed */
        if (s->unpack_i == k || s->setup[k]) return false;
        s->q_wait = false;
        if (!installed(k)) { queue_fail(s, k); return true; }
        s->qpos++;
    } else {                                            /* being fetched */
        if (s->dl == k) return false;
        if (!downloaded(k) || s->bad[k]) { queue_fail(s, k); return true; }
    }
    queue_step(s);
    return true;
}

/* Get or Install on program @i: what it needs first, when anything is
 * missing; true if a queue took it */
static bool queue_start(Store *s, int i, bool install)
{
    int need[STORE_QUEUE_MAX];
    int n = store_requirements(g_store_catalog, i, req_installed, sevenzip_needed(), need, STORE_QUEUE_MAX - 1);
    if (!n) return false;
    if (s->dl >= 0 || s->unpack || s->qn) { set_msg(s, i, "Another download is in progress"); return true; }
    if (needs_admin(s, i, "install")) return true;      /* (what it needs is installed on the way) */
    if (!SysOnline()) {
        for (int k = 0; k < n; k++)
            if (!downloaded(need[k])) { set_msg(s, i, "Failed: no network connection"); return true; }
    }
    memcpy(s->q, need, sizeof(int) * (size_t)n);
    s->q[n] = i;
    s->qn = n + 1;
    s->qpos = 0;
    s->q_install = install;
    s->q_wait = false;
    UiLog("[STORE] %s: needs %d more first\n", g_catalog[i].name, n);
    queue_step(s);
    return true;
}

/* Cancel the queue (and the download it has in flight) */
static void queue_cancel(Store *s)
{
    int app = q_app(s), k = s->q[s->qpos];
    queue_clear(s);
    if (s->dl == k) { dl_stop(s); set_msg(s, k, ""); }
    s->updating[app] = false;
    set_msg(s, app, "");
}

/* The row's button: what it says and what it does */
typedef enum { BTN_GET, BTN_CANCEL, BTN_INSTALL, BTN_RUN, BTN_OPEN, BTN_UPDATE, BTN_NONE } BtnKind;

static bool app_installed(const StoreApp *a)
{
    const There *t = there(a);
    return t->installed || (a->kind == KIND_PORTABLE && t->downloaded);
}
/* The version installed, as last recorded, when the catalog has a newer
 * one, else NULL.  Programs with no record (installed before the Store kept
 * them) or no catalog version have none, as "winget upgrade" lists no
 * Unknown versions */
static const char *app_update(const StoreApp *a)
{
    const char *v = there(a)->have;
    if (!a->version || !app_installed(a) || !v[0] || !strcmp(v, "Unknown")) return NULL;
    return store_version_cmp(a->version, v) > 0 ? v : NULL;
}
static int updates_count(void)
{
    int n = 0;
    for (int i = 0; i < N_APPS; i++) if (app_update(&g_catalog[i])) n++;
    return n;
}

static bool is_runtime(const StoreApp *a) { return a->category == SC_RUNTIMES; }

static BtnKind row_button(const Store *s, int i)
{
    const StoreApp *a = &g_catalog[i];
    if (s->unpack_i == i || s->setup[i] || (s->remover && s->remove_i == i)) return BTN_NONE;
    if (s->dl == i || q_app(s) == i) return BTN_CANCEL;
    if (app_update(a)) return BTN_UPDATE;
    if (there(a)->installed) return is_runtime(a) ? BTN_NONE : BTN_OPEN;
    if (there(a)->downloaded) return a->kind == KIND_PORTABLE ? BTN_RUN : BTN_INSTALL;
    return BTN_GET;
}

/* What stands in the button's place when there is none */
static const char *no_button_text(const Store *s, int i)
{
    if (s->unpack_i == i) return "Unpacking";
    if (s->setup[i]) return "Installing";
    if (s->remover && s->remove_i == i) return "Removing";
    return "Installed";
}

/* Update: the catalog's version fetched (and what it needs, first) and
 * installed over the old one; the download replaces the old one in
 * C:\Downloads */
static void update_start(Store *s, int i)
{
    if (s->dl >= 0 || s->unpack || s->qn) { set_msg(s, i, "Another download is in progress"); return; }
    if (needs_admin(s, i, "update")) return;
    s->updating[i] = true;
    UiLog("[STORE] Updating %s to %s\n", g_catalog[i].name, g_catalog[i].version);   /* (not "NAME: ...", the outcome's form) */
    if (!queue_start(s, i, false)) dl_start(s, i);
    if (s->dl != i && q_app(s) != i) s->updating[i] = false;     /* (it did not start: its line says why) */
}

/* Remove can take @i away: installed, not in the system folders (runtimes'
 * DLLs), and nothing under way for it */
static bool can_remove(const Store *s, int i)
{
    const StoreApp *a = &g_catalog[i];
    return app_installed(a) && !a->system && !s->remover && s->dl != i && q_app(s) != i &&
           s->unpack_i != i && !s->setup[i];
}

/* Remove: "winget uninstall" does it as it would for winget's own installs
 * (an unpacked folder deleted and taken off the Path, a portable download
 * deleted, a setup's uninstaller run from its Uninstall key) */
static void remove_start(Store *s, int i)
{
    char id[130], cmd[200], why[80], m[96];
    if (!can_remove(s, i) || needs_admin(s, i, "remove")) return;
    store_app_id(&g_catalog[i], id, sizeof(id));
    snprintf(cmd, sizeof(cmd), "winget uninstall --id \"%s\" -e -h", id);
    void *p = SysStart("C:\\Windows\\System32\\winget.exe", cmd, "C:\\Windows\\System32", true, why, sizeof(why));
    if (!p) {
        snprintf(m, sizeof(m), "Could not remove: %s", why);
        failed_msg(s, i, m);
        return;
    }
    UiLog("[STORE] Removing %s\n", g_catalog[i].name);
    s->remover = p;
    s->remove_i = i;
    set_msg(s, i, "Removing...");
}

/* winget ended: is the program gone? */
static bool remove_tick(Store *s)
{
    unsigned status = 0;
    char why[96], m[96], id[130];
    if (!s->remover || !SysEnded(s->remover, &status, why, sizeof(why))) return false;
    s->remover = NULL;
    int i = s->remove_i;
    s->remove_i = -1;
    const StoreApp *a = &g_catalog[i];
    look(i);
    if (!app_installed(a)) {
        store_app_id(a, id, sizeof(id));
        record_delete(id);                           /* (winget deleted it too) */
        set_msg(s, i, "Removed");
    } else if (why[0]) {
        snprintf(m, sizeof(m), "Could not remove: winget %s", why);
        failed_msg(s, i, m);
    } else {
        snprintf(m, sizeof(m), "Could not remove: winget stopped with code 0x%X", status);
        failed_msg(s, i, m);
    }
    return true;
}

/* Start program @path: the desktop does, with the user's ordinary rights,
 * and gives a console program a Terminal */
static void open_program(Store *s, int i, const char *path)
{
    if (UiOpen(path)) set_msg(s, i, "");
    else failed_msg(s, i, "Could not start it");
}

static void press(Store *s, int i)
{
    char path[STORE_PATH];
    if (s->catalog_op) { set_msg(s, i, "Wait for catalog refresh"); return; }
    const StoreApp *a = &g_catalog[i];
    look(i);
    switch (row_button(s, i)) {
    case BTN_GET:     if (!queue_start(s, i, false)) dl_start(s, i); break;
    case BTN_CANCEL:  if (s->qn) queue_cancel(s); else dl_cancel(s); break;
    case BTN_INSTALL: if (!queue_start(s, i, true)) run_file(s, i); break;
    case BTN_RUN:
        download_path(a, path);
        if (runs_here(path)) open_program(s, i, path);
        else failed_msg(s, i, "Could not run: this download is not a Windows program");
        break;
    case BTN_UPDATE:  update_start(s, i); break;
    case BTN_OPEN:    if (store_program(a, path)) open_program(s, i, path); break;
    case BTN_NONE:    break;
    }
}

/* -----------------------------------------------------------------------
 * What goes where
 * ----------------------------------------------------------------------- */
/* @a's rating in the nightly badges ("Platinum" ... "Borked"), else a
 * schema 2 catalog's (from its compatibility file), or NULL */
static const char *app_rating(const StoreApp *a)
{
    const StoreBadge *b = store_badge(g_store_badges, a->name);
    return b && b->rating ? b->rating : a->rating;
}
/* 0 Platinum .. 4 Borked; 5: not rated */
static int rating_rank(const char *r)
{
    static const char *ratings[] = { "Platinum", "Gold", "Silver", "Bronze", "Borked" };
    for (int i = 0; r && i < 5; i++) if (!strcmp(r, ratings[i])) return i;
    return 5;
}
/* Starts, but a big part does not work yet: off the shelves and categories */
static bool app_experimental(const StoreApp *a)
{
    int r = rating_rank(app_rating(a));
    return r == 3 || r == 4;
}
/* Passed the last nightly run, or the run does not test it */
static bool app_passing(const StoreApp *a)
{
    const StoreBadge *b = store_badge(g_store_badges, a->name);
    return !b || b->result == BADGE_PASSED;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool contains(const char *text, const char *q)
{
    for (; *text; text++) {
        const char *a = text, *b = q;
        while (*b && lower(*a) == lower(*b)) { a++; b++; }
        if (!*b) return true;
    }
    return false;
}
static bool app_matches(const StoreApp *a, const char *q)
{
    return contains(a->name, q) || contains(a->publisher, q) || contains(a->summary, q) ||
           contains(g_cat_label[a->category], q);
}

static bool on_page(const Store *s, const StoreApp *a)
{
    if (s->query[0]) return app_matches(a, s->query);
    switch (s->page) {
    case PG_MYAPPS:       return app_installed(a);
    case PG_EXPERIMENTAL: return app_experimental(a);
    case PG_UPDATES:      return app_update(a) != NULL;
    case PG_HOME:         return false;
    default:              return a->category == g_page_cat[s->page] && !a->hidden && !app_experimental(a);
    }
}
/* The catalog indices the page lists; returns the count */
static int visible(const Store *s, int *out)
{
    int n = 0;
    for (int i = 0; i < N_APPS; i++)
        if (on_page(s, &g_catalog[i])) out[n++] = i;
    return n;
}

/* Home's shelves.  A shelf holds programs that work: not Experimental, not
 * a runtime or helper (schema 2's "hidden"), and not failing the nightly
 * run; schema 2 says for how many nights, and its programs leave the
 * shelves after two (one failed night does not take a program away) */
static bool on_shelf(const StoreApp *a)
{
    if (a->category == SC_RUNTIMES || a->hidden || app_experimental(a)) return false;
    if (a->nightly == NIGHTLY_FAILED) return a->failed_nights < 2;
    return app_passing(a);
}
/* Up to @cap games for the shelf, the best rated first */
static int shelf_games(int *out, int cap)
{
    int n = 0;
    for (int rank = 0; rank <= 5; rank++)
        for (int i = 0; i < N_APPS && n < cap; i++) {
            const StoreApp *a = &g_catalog[i];
            if (a->category == SC_GAMES && on_shelf(a) && rating_rank(app_rating(a)) == rank) out[n++] = i;
        }
    return n;
}
/* Up to @cap programs of category @cat (0: every app that is not a game or
 * a developer tool), the nightly-tested ones first */
static int shelf_apps(int cat, int *out, int cap)
{
    int n = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < N_APPS && n < cap; i++) {
            const StoreApp *a = &g_catalog[i];
            bool in = cat ? a->category == cat : a->category != SC_GAMES && a->category != SC_DEVELOPER;
            bool tested = store_badge(g_store_badges, a->name) != NULL;
            if (in && on_shelf(a) && tested == !pass) out[n++] = i;
        }
    return n;
}
/* The game Home leads with, or -1 */
static int featured(void)
{
    int i;
    return shelf_games(&i, 1) ? i : N_APPS ? 0 : -1;
}
static int experimental_count(void)
{
    int n = 0;
    for (int i = 0; i < N_APPS; i++) if (app_experimental(&g_catalog[i])) n++;
    return n;
}

/* -----------------------------------------------------------------------
 * Layout: one pass paints, the same pass with a point finds what is there
 * ----------------------------------------------------------------------- */
typedef struct {
    Store  *s;
    bool    paint;                 /* draw; else find what is at (mx, my) */
    int     mx, my;                /* screen point, or -1 */
    Hit     hit;                   /* the last (topmost) thing there */
    GdiRect clip;                  /* the area being laid out */
} Ui;

#define PAD      24                /* a page's side margin */
#define GAP      12                /* between cards */
#define HERO_H   196
#define GAME_H   144               /* a game card: picture, name, rating */
#define CARD_H   72                /* an app card: tile, name, category, button */
#define SHELF_H  34                /* a shelf's heading */
#define DLBAR_H  44

static GdiRect clipped(GdiRect r, GdiRect to)
{
    int x0 = r.x > to.x ? r.x : to.x, y0 = r.y > to.y ? r.y : to.y;
    int x1 = r.x + r.w < to.x + to.w ? r.x + r.w : to.x + to.w;
    int y1 = r.y + r.h < to.y + to.h ? r.y + r.h : to.y + to.h;
    if (x1 <= x0 || y1 <= y0) return RECT(to.x, to.y, 0, 0);
    return RECT(x0, y0, x1 - x0, y1 - y0);
}
/* Clip to @r inside the area; ui_unclip puts the area's clip back */
static void ui_clip(const Ui *u, GdiRect r) { if (u->paint) GdiSetClip(clipped(r, u->clip)); }
static void ui_unclip(const Ui *u) { if (u->paint) GdiSetClip(u->clip); }
static bool ui_seen(const Ui *u, GdiRect r) { return r.y + r.h > u->clip.y && r.y < u->clip.y + u->clip.h; }

/* @r is (kind, i) to the mouse */
static void ui_hit(Ui *u, GdiRect r, int kind, int i)
{
    if (!u->paint && UiHit(r, u->mx, u->my) && UiHit(u->clip, u->mx, u->my)) u->hit = (Hit){ kind, i };
}
static bool ui_down(const Ui *u, int kind, int i) { return u->s->down.kind == kind && u->s->down.i == i; }

/* @text in lines of at most @w pixels from (x, y), at most @max of them
 * (the last ends in "..." when there is more); returns the lines used */
static int ui_wrap(const Ui *u, int x, int y, int w, int max, const char *text, GdiColor fg)
{
    char line[200];
    int lines = 0;
    while (*text && lines < max) {
        int len = 0, fit = 0;                         /* fit: the longest prefix ending at a word's end that fits */
        const char *p = text;
        while (*p && len < (int)sizeof(line) - 4) {
            line[len++] = *p++;
            if (*p && *p != ' ') continue;
            line[len] = 0;
            if (GdiTextW(line) > w && fit) break;
            fit = len;
            if (GdiTextW(line) > w) break;                /* one word wider than the line: cut by the clip */
        }
        if (!fit) fit = len;
        line[fit] = 0;
        text += fit;
        while (*text == ' ') text++;
        if (*text && lines == max - 1) strcpy(line + fit, "...");
        if (u->paint) GdiTextT(x, y + lines * 20, line, fg);
        lines++;
    }
    return lines;
}

static GdiColor rating_color(int rank)
{
    static const GdiColor c[] = { GDI_C(0x2E, 0x8B, 0x57), GDI_C(0xB0, 0x8A, 0x2A), GDI_C(0x6B, 0x78, 0x88),
                                  GDI_C(0x9A, 0x62, 0x3A), GDI_C(0xB0, 0x4A, 0x40), GDI_C(0x2E, 0x8B, 0x57) };
    return c[rank];
}
static const char *rating_meaning(int rank)
{
    static const char *m[] = { "Works out of the box", "Works after the step its note names",
                               "Works, with a minor known problem", "Starts, but a big part doesn't work yet",
                               "Doesn't start yet", "Passed the nightly test" };
    return m[rank];
}
/* @a's standing in the nightly tests as a pill's words ("Platinum",
 * "Verified", "Failed last nightly"); false when they do not test it */
static bool badge_text(const StoreApp *a, char *out, size_t cap, GdiColor *color)
{
    const StoreBadge *b = store_badge(g_store_badges, a->name);
    if (!b) return false;
    int rank = rating_rank(b->rating);
    if (b->result != BADGE_PASSED) { snprintf(out, cap, "Failed last nightly"); *color = rating_color(4); }
    else { snprintf(out, cap, "%s", b->rating ? b->rating : "Verified"); *color = rating_color(rank); }
    return true;
}
/* The pill at (x, y); returns its width, 0 without one */
static int ui_badge(const Ui *u, const StoreApp *a, int x, int y)
{
    char text[40]; GdiColor color;
    if (!badge_text(a, text, sizeof(text), &color)) return 0;
    int w = GdiTextW(text) + 16;
    if (u->paint) {
        GdiRoundRect(RECT(x, y, w, GDI_FONT_H + 6), (GDI_FONT_H + 6) / 2, color, GDI_TRANSPARENT);
        GdiTextT(x + 8, y + 3, text, GDI_WHITE);
    }
    return w;
}

/* Picture @ic over @r: filling it (the caller's clip crops it) when @cover,
 * else all of it inside @r; false if it cannot be decoded */
static bool pic_draw(GdiIcon *ic, GdiRect r, bool cover)
{
    if (!ic || !IconDecode(ic, 0) || ic->img[0].pw <= 0 || ic->img[0].ph <= 0) return false;
    const IconImage *im = &ic->img[0];
    int w = r.w, h = (int)((INT64)r.w * im->ph / im->pw);
    if (cover ? h < r.h : h > r.h) { h = r.h; w = (int)((INT64)r.h * im->pw / im->ph); }
    GdiDrawImage(RECT(r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h), im->px, im->pw, im->ph);
    return true;
}

/* @a's icon from its nightly test, else its letter tile */
static void app_tile(const StoreApp *a, int x, int y, int sz)
{
    if (IconDraw(app_pic(a, 0), x, y, sz)) return;
    GdiRoundGradV(RECT(x, y, sz, sz), sz * 22 / 100, GdiLerp(a->color, GDI_WHITE, 40), a->color);
    GdiTextCenter(x, y + (sz - GDI_FONT_H) / 2, sz, a->label, GDI_WHITE);
}
/* The picture a card or Home's lead shows for @a: the screenshot its
 * nightly test took, else its colour, deepening, with its tile in the middle */
static void app_art(const Ui *u, const StoreApp *a, GdiRect r, int rad, int tile)
{
    GdiIcon *shot = app_pic(a, 1);
    if (shot) {
        ui_clip(u, r);
        bool drawn = pic_draw(shot, r, true);
        ui_unclip(u);
        if (drawn) return;
    }
    GdiRoundGradV(r, rad, GdiLerp(a->color, GDI_BLACK, 110), GdiLerp(a->color, GDI_BLACK, 200));
    app_tile(a, r.x + (r.w - tile) / 2, r.y + (r.h - tile) / 2, tile);
}

/* App @i's button in @br: what the row's state makes it, or the words that
 * stand in its place */
static void ui_button(Ui *u, int i, GdiRect br)
{
    static const char *labels[] = { "Get", "Cancel", "Install", "Run", "Open", "Update", "" };
    BtnKind b = row_button(u->s, i);
    if (b != BTN_NONE) ui_hit(u, br, HIT_BTN, i);
    if (!u->paint) return;
    if (ui_down(u, HIT_BTN, i)) br.y += 1;
    if (b == BTN_NONE) GdiTextCenter(br.x, br.y + (br.h - GDI_FONT_H) / 2, br.w, no_button_text(u->s, i), UI_TEXT3);
    else UiButton(br, labels[b], b == BTN_GET || b == BTN_INSTALL || b == BTN_OPEN || b == BTN_UPDATE);
}

/* The line under a row's summary: what its download or install is doing or
 * how it ended, else its size and compatibility note; true: a failure */
static bool status_line(const Store *s, int i, char *line, size_t cap)
{
    const StoreApp *a = &g_catalog[i];
    const char *have = app_update(a);
    if (s->msg[i][0]) snprintf(line, cap, "%s", s->msg[i]);
    else if (have) snprintf(line, cap, "Update available: %s (you have %s)", a->version, have);
    else if (app_installed(a)) snprintf(line, cap, "Installed  -  %s", a->note);
    else if (a->size_mb) snprintf(line, cap, "%u MB  -  %s", a->size_mb, a->note);
    else snprintf(line, cap, "%s", a->note);
    return s->msg[i][0] && s->bad[i];
}

/* A list of rows, one per app, from @y; returns its height */
static int page_rows(Ui *u, GdiRect lr, int y)
{
    Store *s = u->s;
    static int idx[STORE_MAX_APPS];       /* (static: 1024 apps would crowd the 16 KiB stack) */
    int n = visible(s, idx);
    if (s->page == PG_MYAPPS && !s->query[0]) {     /* those with an update first */
        static int rest[STORE_MAX_APPS];
        int k = 0, nr = 0;
        for (int j = 0; j < n; j++) {
            if (app_update(&g_catalog[idx[j]])) idx[k++] = idx[j];
            else rest[nr++] = idx[j];
        }
        memcpy(idx + k, rest, sizeof(int) * (size_t)nr);
    }
    if (!n) {
        const char *none = s->query[0] ? "Nothing in the App Store matches that."
                         : s->page == PG_MYAPPS ? "Nothing from the App Store is installed yet."
                         : s->page == PG_UPDATES ? "Every app from the App Store is up to date. NovaOS itself updates in Settings > NovaOS Update."
                         : s->page == PG_EXPERIMENTAL ? "No experimental apps: the nightly ratings arrive with a refresh (F5)."
                         : "No apps here.";
        if (u->paint) GdiTextT(lr.x + PAD, y + 20, none, UI_TEXT2);
        return 60;
    }
    for (int k = 0; k < n; k++) {
        int i = idx[k];
        const StoreApp *a = &g_catalog[i];
        int ry = y + 6 + k * ROW_H;
        GdiRect card = RECT(lr.x + 20, ry, lr.w - 40, ROW_H - 8);
        if (!ui_seen(u, card)) continue;
        ui_hit(u, card, HIT_APP, i);
        GdiRect br = RECT(lr.x + lr.w - BTN_W - 20, ry + (ROW_H - BTN_H) / 2 - 4, BTN_W, BTN_H);
        if (u->paint) {
            GdiRoundRect(card, 6, UI_CARD, GDI_TRANSPARENT);
            app_tile(a, card.x + 14, ry + (ROW_H - 8 - TILE) / 2, TILE);
            int tx = card.x + 14 + TILE + 16;
            /* name, badge, publisher and description, cut to the room before the button */
            ui_clip(u, RECT(lr.x, lr.y, lr.w - BTN_W - 32, lr.h));
            GdiTextBold(tx, ry + 10, a->name, UI_TEXT);
            int nx = tx + GdiTextBoldW(a->name) + 10;
            int bw = ui_badge(u, a, nx, ry + 7);
            if (bw) nx += bw + 10;
            GdiTextT(nx, ry + 10, a->publisher, UI_TEXT3);
            GdiTextT(tx, ry + 30, a->summary, UI_TEXT2);
            char line[96];
            bool failed = status_line(s, i, line, sizeof(line));
            GdiTextT(tx, ry + 50, line, failed ? GDI_C(0xFF, 0x8A, 0x80) : UI_TEXT3);
            ui_unclip(u);
        }
        ui_button(u, i, br);
    }
    return n * ROW_H + 12;
}

/* -----------------------------------------------------------------------
 * Home
 * ----------------------------------------------------------------------- */
/* How many cards at least @min wide fit in @w, and (*cw) how wide each is */
static int cards_across(int w, int min, int *cw)
{
    int n = (w + GAP) / (min + GAP);
    if (n < 1) n = 1;
    *cw = (w - (n - 1) * GAP) / n;
    return n;
}

/* A shelf's heading at @y: its name, what it holds, and "See all" (to
 * @page; none for -1) */
static void shelf_head(Ui *u, GdiRect lr, int y, const char *name, const char *sub, int page)
{
    const char *all = "See all";
    GdiRect link = RECT(lr.x + lr.w - PAD - GdiTextW(all) - 8, y, GdiTextW(all) + 16, 24);
    if (page >= 0) ui_hit(u, link, HIT_NAV, page);
    if (!u->paint) return;
    GdiTextBold(lr.x + PAD, y + 4, name, UI_TEXT);
    GdiTextT(lr.x + PAD + GdiTextBoldW(name) + 12, y + 4, sub, UI_TEXT3);
    if (page >= 0) GdiTextT(link.x + 8, y + 4, all, UI_ACCENT);
}

/* The lead: one game that works, with its picture, what it is and Get */
static void home_hero(Ui *u, GdiRect lr, int y, int i)
{
    const StoreApp *a = &g_catalog[i];
    GdiRect card = RECT(lr.x + PAD, y, lr.w - 2 * PAD, HERO_H);
    if (!ui_seen(u, card)) return;
    int art_w = card.w * 42 / 100;
    ui_hit(u, card, HIT_APP, i);
    int tx = card.x + art_w + 24, tw = card.w - art_w - 48;
    GdiRect br = RECT(card.x + card.w - BTN_W - 20, card.y + HERO_H - BTN_H - 22, BTN_W, BTN_H);
    if (u->paint) {
        const StoreBadge *b = store_badge(g_store_badges, a->name);
        GdiRoundRect(card, 10, UI_CARD, GDI_TRANSPARENT);
        app_art(u, a, RECT(card.x, card.y, art_w, HERO_H), 10, 96);
        ui_clip(u, RECT(tx, card.y, tw, HERO_H));
        GdiTextT(tx, card.y + 22, b && b->result == BADGE_PASSED ? "Played on NovaOS last night" : "Featured", UI_ACCENT);
        GdiTextLarge(tx, card.y + 44, a->name, UI_TEXT);
        char line[160];
        if (a->size_mb) snprintf(line, sizeof(line), "%s  -  %s  -  %u MB", a->publisher, g_cat_label[a->category], a->size_mb);
        else snprintf(line, sizeof(line), "%s  -  %s", a->publisher, g_cat_label[a->category]);
        GdiTextT(tx, card.y + 80, line, UI_TEXT3);
        ui_wrap(u, tx, card.y + 106, tw, 2, a->summary, UI_TEXT2);
        ui_clip(u, RECT(tx, card.y, br.x - 12 - tx, HERO_H));
        int bw = ui_badge(u, a, tx, br.y + 4);
        if (bw) GdiTextT(tx + bw + 10, br.y + 7, rating_meaning(rating_rank(app_rating(a))), UI_TEXT3);
        ui_unclip(u);
    }
    ui_button(u, i, br);
}

/* A game's card: its picture, its name and its rating */
static void game_card(Ui *u, GdiRect r, int i)
{
    const StoreApp *a = &g_catalog[i];
    if (!ui_seen(u, r)) return;
    ui_hit(u, r, HIT_APP, i);
    if (!u->paint) return;
    GdiRoundRect(r, 8, UI_CARD, GDI_TRANSPARENT);
    app_art(u, a, RECT(r.x, r.y, r.w, 92), 8, 48);
    GdiFillRect(RECT(r.x, r.y + 84, r.w, 8), UI_CARD);          /* (the picture's lower corners are square) */
    ui_clip(u, RECT(r.x + 10, r.y, r.w - 20, r.h));
    GdiTextBold(r.x + 10, r.y + 94, a->name, UI_TEXT);
    if (!ui_badge(u, a, r.x + 10, r.y + 116)) GdiTextT(r.x + 10, r.y + 118, a->publisher, UI_TEXT3);
    ui_unclip(u);
}

/* An app's card: its tile, name, category and button */
static void app_card(Ui *u, GdiRect r, int i)
{
    const StoreApp *a = &g_catalog[i];
    if (!ui_seen(u, r)) return;
    ui_hit(u, r, HIT_APP, i);
    GdiRect br = RECT(r.x + r.w - 76, r.y + (r.h - BTN_H) / 2, 64, BTN_H);
    if (u->paint) {
        GdiRoundRect(r, 8, UI_CARD, GDI_TRANSPARENT);
        app_tile(a, r.x + 12, r.y + (r.h - 44) / 2, 44);
        ui_clip(u, RECT(r.x + 68, r.y, br.x - 8 - (r.x + 68), r.h));
        GdiTextBold(r.x + 68, r.y + 17, a->name, UI_TEXT);
        GdiTextT(r.x + 68, r.y + 38, g_cat_label[a->category], UI_TEXT3);
        ui_unclip(u);
    }
    ui_button(u, i, br);
}

/* A shelf of app cards, @rows rows of them; returns the height used */
static int shelf_cards(Ui *u, GdiRect lr, int y, const char *name, const char *sub, int page, int cat, int rows)
{
    int cw, across = cards_across(lr.w - 2 * PAD, 300, &cw);
    int idx[24], n = shelf_apps(cat, idx, across * rows > 24 ? 24 : across * rows);
    if (!n) return 0;
    shelf_head(u, lr, y, name, sub, page);
    for (int k = 0; k < n; k++)
        app_card(u, RECT(lr.x + PAD + (k % across) * (cw + GAP), y + SHELF_H + (k / across) * (CARD_H + GAP), cw, CARD_H),
                 idx[k]);
    return SHELF_H + ((n + across - 1) / across) * (CARD_H + GAP) + 12;
}

static int page_home(Ui *u, GdiRect lr, int y0)
{
    int y = y0 + 16;
    int lead = featured();
    if (lead < 0) {
        if (u->paint) GdiTextT(lr.x + PAD, y + 4, "The App Store has no catalog yet: press F5 to fetch it.", UI_TEXT2);
        return 60;
    }
    home_hero(u, lr, y, lead);
    y += HERO_H + 20;

    int cw, across = cards_across(lr.w - 2 * PAD, 150, &cw);
    int idx[16], n = shelf_games(idx, across > 16 ? 16 : across);
    if (n) {
        shelf_head(u, lr, y, "Games that play well", g_store_badges ? "Platinum, Gold and Silver" : "", PG_GAMES);
        for (int k = 0; k < n; k++)
            game_card(u, RECT(lr.x + PAD + k * (cw + GAP), y + SHELF_H, cw, GAME_H), idx[k]);
        y += SHELF_H + GAME_H + 24;
    }
    y += shelf_cards(u, lr, y, "Everyday apps", "", -1, 0, 3);
    y += shelf_cards(u, lr, y, "Developer tools", "", PG_DEVELOPER, SC_DEVELOPER, 2);

    int ex = experimental_count();
    if (ex) {
        GdiRect card = RECT(lr.x + PAD, y + 4, lr.w - 2 * PAD, 56);
        GdiRect br = RECT(card.x + card.w - 76, card.y + 13, 64, BTN_H);
        ui_hit(u, br, HIT_NAV, PG_EXPERIMENTAL);
        if (u->paint && ui_seen(u, card)) {
            char line[160];
            snprintf(line, sizeof(line), "%d experimental app%s start%s on NovaOS, but a big part doesn't work yet.  "
                      "They stay off the shelves.", ex, ex == 1 ? "" : "s", ex == 1 ? "s" : "");
            GdiRoundRect(card, 8, GDI_TRANSPARENT, UI_LINE);
            ui_clip(u, RECT(card.x, card.y, br.x - 8 - card.x, card.h));
            GdiTextT(card.x + 16, card.y + 20, line, UI_TEXT2);
            ui_unclip(u);
            UiButton(br, "Show", false);
        }
        y += 56 + 16;
    }
    return y + 12 - y0;
}

/* -----------------------------------------------------------------------
 * An app's page
 * ----------------------------------------------------------------------- */
static int detail_fact(const Ui *u, int x, int y, const char *label, const char *value)
{
    int w = GdiTextW(label) > GdiTextBoldW(value) ? GdiTextW(label) : GdiTextBoldW(value);
    if (u->paint) {
        GdiTextT(x, y, label, UI_TEXT3);
        GdiTextBold(x, y + 20, value, UI_TEXT);
    }
    return w + 36;
}

static int page_detail(Ui *u, GdiRect lr, int y0)
{
    Store *s = u->s;
    int i = s->detail;
    const StoreApp *a = &g_catalog[i];
    const StoreBadge *b = store_badge(g_store_badges, a->name);
    int x = lr.x + PAD, w = lr.w - 2 * PAD, y = y0 + 12;
    char line[200];

    /* its tile, name and publisher, and the button */
    GdiRect br = RECT(x + w - BTN_W, y + 8, BTN_W, BTN_H);
    GdiRect rb = RECT(br.x - BTN_W - 10, br.y, BTN_W, BTN_H);     /* Remove, when it can */
    bool removable = can_remove(s, i);
    if (removable) ui_hit(u, rb, HIT_REMOVE, i);
    if (u->paint) {
        app_tile(a, x, y, 88);
        ui_clip(u, RECT(x + 108, lr.y, (removable ? rb.x : br.x) - 12 - (x + 108), lr.h));
        GdiTextLarge(x + 108, y + 2, a->name, UI_TEXT);
        GdiTextT(x + 108, y + 38, a->publisher, UI_TEXT2);
        int bw = ui_badge(u, a, x + 108, y + 62);
        if (bw) GdiTextT(x + 108 + bw + 10, y + 65, b->result == BADGE_PASSED ? rating_meaning(rating_rank(b->rating))
                                                                              : "It did not pass last night's test", UI_TEXT3);
        else GdiTextT(x + 108, y + 65, "The nightly tests don't cover this one yet", UI_TEXT3);
        ui_unclip(u);
    }
    ui_button(u, i, br);
    if (removable && u->paint) {
        if (ui_down(u, HIT_REMOVE, i)) rb.y += 1;
        UiButton(rb, "Remove", false);
    }
    y += 88 + 14;
    if (s->msg[i][0]) {
        if (u->paint) GdiTextT(x, y, s->msg[i], s->bad[i] ? GDI_C(0xFF, 0x8A, 0x80) : UI_TEXT2);
        y += 24;
    }

    /* the facts */
    if (u->paint) GdiFillRect(RECT(x, y, w, 1), UI_LINE);
    y += 14;
    int fx = x;
    fx += detail_fact(u, fx, y, "Category", g_cat_label[a->category]);
    if (a->size_mb) { snprintf(line, sizeof(line), "%u MB", a->size_mb); fx += detail_fact(u, fx, y, "Download", line); }
    if (a->version) fx += detail_fact(u, fx, y, "Version", a->version);
    const char *have = there(a)->have;
    if (app_installed(a) && have[0] && (!a->version || strcmp(have, a->version)))
        fx += detail_fact(u, fx, y, "You have", have);
    if (b) {
        fx += detail_fact(u, fx, y, "Last nightly test", b->result == BADGE_PASSED ? "Passed" : "Failed");
        fx += detail_fact(u, fx, y, b->result == BADGE_PASSED ? "Tested" : "Last passed",
                          a->tested ? a->tested : b->result == BADGE_PASSED ? g_store_badges->date : "Not yet");
    }
    if (a->nreq) {
        int n = 0;
        line[0] = 0;
        for (int q = 0; q < a->nreq && n < (int)sizeof(line) - 1; q++)
            n += snprintf(line + n, sizeof(line) - (size_t)n, "%s%s", q ? ", " : "", g_catalog[a->req[q]].name);
        fx += detail_fact(u, fx, y, "Get also installs", line);
    }
    fx += detail_fact(u, fx, y, "On this PC", there(a)->installed ? "Installed" : there(a)->downloaded ? "Downloaded" : "Not installed");
    y += 44 + 14;
    if (u->paint) GdiFillRect(RECT(x, y, w, 1), UI_LINE);
    y += 18;

    /* what the nightly test saw */
    GdiIcon *shot = app_pic(a, 1);
    if (shot) {
        if (u->paint) GdiTextBold(x, y, "Running on NovaOS", UI_TEXT);
        y += 26;
        int sw = w < 640 ? w : 640, sh = sw * 10 / 16;
        if (u->paint) pic_draw(shot, RECT(x, y, sw, sh), false);
        y += sh + 18;
    }

    if (u->paint) GdiTextBold(x, y, "About", UI_TEXT);
    y += 26;
    y += ui_wrap(u, x, y, w, 6, a->summary, UI_TEXT2) * 20 + 18;

    if (u->paint) GdiTextBold(x, y, "On NovaOS", UI_TEXT);
    y += 26;
    y += ui_wrap(u, x, y, w, 10, a->note, UI_TEXT2) * 20 + 18;

    /* the compatibility list's lines (schema 2) */
    if (a->works) {
        if (u->paint) GdiTextBold(x, y, "What works", UI_TEXT);
        y += 26;
        y += ui_wrap(u, x, y, w, 6, a->works, UI_TEXT2) * 20 + 18;
    }
    if (a->problems) {
        if (u->paint) GdiTextBold(x, y, "Known problems", UI_TEXT);
        y += 26;
        y += ui_wrap(u, x, y, w, 6, a->problems, UI_TEXT2) * 20 + 18;
    }

    if (a->category != SC_RUNTIMES) {
        if (u->paint) GdiTextBold(x, y, "From the Terminal", UI_TEXT);
        y += 26;
        if (a->id) snprintf(line, sizeof(line), "winget install %s", a->id);
        else snprintf(line, sizeof(line), "store install %s", a->name);
        if (u->paint) GdiTextT(x, y, line, UI_TEXT2);
        y += 20 + 18;
    }
    return y - y0;
}

/* -----------------------------------------------------------------------
 * The window
 * ----------------------------------------------------------------------- */
/* What the page's header says: empty for Home, which has none */
static void page_title(const Store *s, char *out, size_t cap)
{
    if (s->detail >= 0) snprintf(out, cap, "%s", g_catalog[s->detail].name);
    else if (s->query[0]) snprintf(out, cap, "Results for \"%s\"", s->query);
    else snprintf(out, cap, "%s", s->page == PG_HOME ? "" : g_page_name[s->page]);
}
static int head_h(const Store *s) { return s->detail < 0 && !s->query[0] && s->page == PG_HOME ? 0 : HEAD_H; }

/* The page's area (client-relative): beside the sidebar, under the header,
 * left of the scroll bar's place */
static GdiRect r_list(const Store *s, GdiRect c)
{
    int h = head_h(s);
    return RECT(SIDE_W, h, c.w - SIDE_W - UI_SB_W, c.h - h);
}
static GdiRect r_bar(const Store *s, GdiRect c)
{
    int h = head_h(s);
    return RECT(c.w - UI_SB_W, h, UI_SB_W, c.h - h);
}

/* The page at @lr, scrolled; returns its whole height */
static int page_content(Ui *u, GdiRect lr)
{
    Store *s = u->s;
    int y = lr.y - s->bar.pos;
    u->clip = lr;
    ui_unclip(u);
    if (s->detail >= 0) return page_detail(u, lr, y);
    if (s->query[0]) return page_rows(u, lr, y);
    if (s->page == PG_HOME) return page_home(u, lr, y);
    return page_rows(u, lr, y);
}

/* The sidebar: the search box, the pages, and the catalog's state */
#define NAV_Y    96
#define NAV_H    32
static GdiRect r_nav(GdiRect c, int i)
{
    return RECT(c.x + 8, c.y + NAV_Y + i * NAV_H + (i >= PG_MYAPPS ? 13 : 0), SIDE_W - 16, NAV_H - 2);
}
static void sidebar(Ui *u, GdiRect c)
{
    Store *s = u->s;
    u->clip = RECT(c.x, c.y, SIDE_W, c.h);
    ui_unclip(u);
    for (int i = 0; i < PG_COUNT; i++) ui_hit(u, r_nav(c, i), HIT_NAV, i);
    int fy = c.y + c.h - 88, nav_end = c.y + NAV_Y + PG_COUNT * NAV_H + 13;
    GdiRect link = RECT(c.x + 8, fy + 62, GdiTextW("Refresh") + 8, 22);
    if (fy >= nav_end) ui_hit(u, link, HIT_REFRESH, 0);
    if (!u->paint) return;

    GdiFillRect(u->clip, UI_PANEL);
    AppDrawIcon(APP_STORE, c.x + 14, c.y + 12, 28);
    GdiTextBold(c.x + 52, c.y + 18, "App Store", UI_TEXT);

    GdiRect box = RECT(c.x + 10, c.y + 52, SIDE_W - 20, 32);
    GdiRoundRect(box, 6, UI_BG, s->query[0] ? UI_ACCENT : UI_LINE);
    AppDrawGlyph(GL_SEARCH, box.x + 9, box.y + 8, 16, UI_TEXT3);
    ui_clip(u, RECT(box.x + 32, box.y, box.w - 40, box.h));
    if (s->query[0]) {
        GdiTextT(box.x + 32, box.y + 8, s->query, UI_TEXT);
        GdiFillRect(RECT(box.x + 33 + GdiTextW(s->query), box.y + 8, 1, GDI_FONT_H), UI_TEXT);
    } else {
        char hint[32];
        snprintf(hint, sizeof(hint), "Search %d apps", N_APPS);
        GdiTextT(box.x + 32, box.y + 8, hint, UI_TEXT3);
    }
    ui_unclip(u);

    bool chosen = s->detail < 0 && !s->query[0];
    for (int i = 0; i < PG_COUNT; i++) {
        GdiRect r = r_nav(c, i);
        bool on = chosen && i == s->page;
        if (on) {
            GdiRoundRect(r, 4, UI_HOVER, GDI_TRANSPARENT);
            GdiFillRect(RECT(r.x, r.y + 8, 3, r.h - 16), UI_ACCENT);
        }
        GdiTextT(r.x + 14, r.y + (r.h - GDI_FONT_H) / 2, g_page_name[i], on ? UI_TEXT : UI_TEXT2);
        int nu = i == PG_UPDATES ? updates_count() : 0;   /* Updates: how many apps have one */
        if (nu) {
            char cnt[8];
            snprintf(cnt, sizeof(cnt), "%d", nu);
            int pw = GdiTextW(cnt) + 14, ph = GDI_FONT_H + 4;
            GdiRect pill = RECT(r.x + r.w - pw - 10, r.y + (r.h - ph) / 2, pw, ph);
            GdiRoundRect(pill, ph / 2, UI_ACCENT, GDI_TRANSPARENT);
            GdiTextCenter(pill.x, pill.y + 2, pill.w, cnt, GDI_WHITE);
        }
    }
    GdiFillRect(RECT(c.x + 16, r_nav(c, PG_MYAPPS).y - 7, SIDE_W - 32, 1), UI_LINE);

    /* what the shelves rest on, and the catalog */
    if (fy < nav_end) return;
    if (g_store_badges) {
        char when[96];
        snprintf(when, sizeof(when), "Ratings are from the nightly app tests of %s.", g_store_badges->date);
        ui_wrap(u, c.x + 12, fy, SIDE_W - 24, 2, when, UI_TEXT3);
    } else {
        ui_wrap(u, c.x + 12, fy, SIDE_W - 24, 2, "Ratings from the nightly app tests arrive with a refresh.", UI_TEXT3);
    }
    GdiTextT(c.x + 12, fy + 44, s->catalog_msg, UI_TEXT3);
    GdiTextT(link.x + 4, link.y + 3, s->catalog_op ? "Refreshing" : "Refresh", s->catalog_op ? UI_TEXT3 : UI_ACCENT);
}

/* The header of every page but Home: an app page's way back, the page's
 * name and how many apps it lists */
static void header(Ui *u, GdiRect c)
{
    Store *s = u->s;
    if (!head_h(s)) return;
    u->clip = RECT(c.x + SIDE_W, c.y, c.w - SIDE_W, HEAD_H);
    ui_unclip(u);
    int x = c.x + SIDE_W + PAD;
    if (s->detail >= 0) {
        GdiRect back = RECT(x - 8, c.y + 12, 76, BTN_H);
        ui_hit(u, back, HIT_BACK, 0);
        if (u->paint) {
            if (ui_down(u, HIT_BACK, 0)) back.y += 1;
            UiButton(back, "", false);
            AppDrawGlyph(GL_BACK, back.x + 10, back.y + 7, 16, UI_TEXT2);
            GdiTextT(back.x + 32, back.y + (back.h - GDI_FONT_H) / 2, "Back", UI_TEXT);
            GdiFillRect(RECT(c.x + SIDE_W, c.y + HEAD_H - 1, c.w - SIDE_W, 1), UI_LINE);
        }
        return;
    }
    if (!u->paint) return;
    char title[96];
    page_title(s, title, sizeof(title));
    GdiTextLarge(x, c.y + 14, title, UI_TEXT);
    {
        static int idx[STORE_MAX_APPS];   /* (static: off the stack) */
        int n = visible(s, idx);
        char cnt[32];
        int nu = s->page == PG_MYAPPS && !s->query[0] ? updates_count() : 0;
        if (nu) snprintf(cnt, sizeof(cnt), "%d app%s, %d update%s", n, n == 1 ? "" : "s", nu, nu == 1 ? "" : "s");
        else snprintf(cnt, sizeof(cnt), "%d app%s", n, n == 1 ? "" : "s");
        GdiTextT(c.x + c.w - 24 - GdiTextW(cnt), c.y + 22, cnt, UI_TEXT3);
    }
    GdiFillRect(RECT(c.x + SIDE_W, c.y + HEAD_H - 1, c.w - SIDE_W, 1), UI_LINE);
}

/* What the Store is fetching or installing, over the foot of the page: the
 * app, how far it is, and Cancel while it can be.  During a queue the bar
 * is the program's: which of what it needs is on its way, and how many
 * more are to come */
static void download_bar(Ui *u, GdiRect c)
{
    Store *s = u->s;
    int i = s->dl >= 0 ? s->dl : s->unpack_i;
    if (s->qn) i = s->q[s->qpos];
    if (i < 0) return;
    int shown = s->qn ? q_app(s) : i;                  /* the name and tile */
    bool cancel = s->dl >= 0 || s->qn;
    const StoreApp *a = &g_catalog[i];
    GdiRect r = RECT(c.x + SIDE_W + 16, c.y + c.h - DLBAR_H - 12, c.w - SIDE_W - UI_SB_W - 32, DLBAR_H);
    u->clip = c;
    ui_unclip(u);
    ui_hit(u, r, HIT_NONE, 0);                         /* (nothing under it takes the click) */
    GdiRect br = RECT(r.x + r.w - 84, r.y + 7, 76, BTN_H);
    if (cancel) ui_hit(u, br, HIT_BTN, shown);
    if (!u->paint) return;
    GdiDropShadow(r, 8, 12, 90);
    GdiRoundRect(r, 8, GDI_C(0x26, 0x2B, 0x31), GDI_C(0x4A, 0x52, 0x5C));
    app_tile(&g_catalog[shown], r.x + 8, r.y + 8, 28);
    int tx = r.x + 46;
    GdiTextBold(tx, r.y + 14, g_catalog[shown].name, UI_TEXT);
    tx += GdiTextBoldW(g_catalog[shown].name) + 12;
    int end = cancel ? br.x - 12 : r.x + r.w - 12;
    /* the bar: the bytes so far of the catalog's size, which is rounded */
    if (s->dl >= 0 && s->phase == DL_FETCH && a->size_mb) {
        int bw = 140, got = (int)(s->got >> 10), all = (int)a->size_mb << 10;
        int fill = got >= all ? bw - 4 : (int)((INT64)bw * got / all);
        GdiRect bar = RECT(end - bw, r.y + 19, bw, 6);
        GdiRoundRect(bar, 3, GDI_C(0x3A, 0x41, 0x4A), GDI_TRANSPARENT);
        if (fill > 3) GdiRoundRect(RECT(bar.x, bar.y, fill, 6), 3, UI_ACCENT, GDI_TRANSPARENT);
        end = bar.x - 14;
    }
    ui_clip(u, RECT(tx, r.y, end - tx, r.h));
    const char *what = s->msg[i][0] ? s->msg[i] : s->dl >= 0 ? "Starting..." : s->setup[i] ? "Installing" : "Unpacking";
    if (s->qn) {
        char line[200];
        int more = s->qn - 2 - s->qpos;                 /* (after this one, before the program) */
        if (more > 0) snprintf(line, sizeof(line), "%s, which it needs: %s; %d more queued", a->name, what, more);
        else snprintf(line, sizeof(line), "%s, which it needs: %s", a->name, what);
        GdiTextT(tx, r.y + 14, line, UI_TEXT2);
    } else GdiTextT(tx, r.y + 14, what, UI_TEXT2);
    ui_unclip(u);
    if (cancel) {
        if (ui_down(u, HIT_BTN, shown)) br.y += 1;
        UiButton(br, "Cancel", false);
    }
}

/* The whole window: painted, or (paint false) searched for what is at the
 * client point (x, y).  Returns the page's height */
static int store_layout(Store *s, GdiRect c, bool paint, int x, int y, Hit *hit)
{
    Ui u = { .s = s, .paint = paint, .mx = c.x + x, .my = c.y + y, .hit = { HIT_NONE, 0 } };
    GdiRect lr = r_list(s, c);
    lr.x += c.x; lr.y += c.y;
    int h = page_content(&u, lr);
    header(&u, c);
    sidebar(&u, c);
    download_bar(&u, c);
    if (paint) GdiSetClip(c);
    if (hit) *hit = u.hit;
    return h;
}

/* The scroll bar's range: the page's height, a window of it in view */
static void set_bar(Store *s, GdiRect c)
{
    if (s->detail >= N_APPS) s->detail = -1;
    s->bar.vert = true;
    s->bar.line = ROW_H;
    int h = store_layout(s, c, false, -1, -1, NULL);
    if (s->dl >= 0 || s->unpack_i >= 0 || s->qn) h += DLBAR_H + 16;      /* (the last row clears the bar) */
    UiScrollSet(&s->bar, h, c.h - head_h(s));
}

/* One line in the serial log when the view changes (what the self-test
 * reads): the page, how far it is scrolled, the bar and where the page is
 * on the screen */
static void log_view(WND *w, Store *s, GdiRect c)
{
    if (s->bar.held != UI_SB_NONE) return;
    int ox, oy;
    WmClientOrigin(w, &ox, &oy);
    GdiRect lr = r_list(s, c);
    int maxpos = s->bar.max > s->bar.page ? s->bar.max - s->bar.page : 0;
    char title[96];
    page_title(s, title, sizeof(title));
    int key = s->detail >= 0 ? 1000 + s->detail : s->page;
    for (const char *q = s->query; *q; q++) key = key * 31 + *q;
    int now[8] = { key, s->bar.pos, maxpos, s->bar.page, ox + lr.x, oy + lr.y, lr.w, lr.h };
    if (!memcmp(now, s->logged, sizeof(now))) return;
    memcpy(s->logged, now, sizeof(now));
    UiLog("[STORE] view: %s: scrolled %d of %d px, page %d; bar:%s; list %d,%d %dx%d\n", title[0] ? title : "Home",
            s->bar.pos, maxpos, s->bar.page, UiScrollNeeded(&s->bar) ? " vertical" : "",
            ox + lr.x, oy + lr.y, lr.w, lr.h);
}

static void store_paint(WND *w)
{
    Store *s = w->user;
    GdiRect c = WmClientRect(w);
    set_bar(s, c);
    store_layout(s, c, true, -1, -1, NULL);
    UiScrollDraw(&s->bar, r_bar(s, c), c);
    log_view(w, s, c);
}

/* -----------------------------------------------------------------------
 * Input
 * ----------------------------------------------------------------------- */
static void go_page(Store *s, int page)
{
    s->page = page; s->detail = -1; s->query[0] = 0;
    UiScrollTo(&s->bar, 0);
}
static void go_detail(Store *s, int i)
{
    s->back_pos = s->bar.pos;
    s->detail = i;
    s->media_want = true;                   /* (its screenshot comes first) */
    UiScrollTo(&s->bar, 0);
    UiLog("[STORE] page: %s\n", g_catalog[i].name);
}
static void go_back(Store *s, GdiRect c)
{
    s->detail = -1;
    set_bar(s, c);
    UiScrollTo(&s->bar, s->back_pos);
}

static void store_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Store *s = w->user;
    GdiRect c = WmClientRect(w);
    set_bar(s, c);
    /* the scroll bar first: a press on it, and its drag until release */
    if (UiScrollMouse(&s->bar, msg, x, y)) return;
    Hit hit;
    switch (msg) {
    case WM_MOUSE_DOWN:
    case WM_MOUSE_DBLCLK:
        store_layout(s, c, false, x, y, &s->down);
        break;
    case WM_MOUSE_UP: {
        Hit down = s->down;
        s->down.kind = HIT_NONE;
        store_layout(s, c, false, x, y, &hit);
        if (hit.kind != down.kind || hit.i != down.i) break;
        switch (hit.kind) {
        case HIT_BTN:     press(s, hit.i); break;
        case HIT_APP:     go_detail(s, hit.i); break;
        case HIT_NAV:     go_page(s, hit.i); break;
        case HIT_REFRESH: catalog_refresh(s); break;
        case HIT_BACK:    go_back(s, c); break;
        case HIT_REMOVE:  if (!s->catalog_op) remove_start(s, hit.i); break;
        }
        break; }
    case WM_MOUSE_WHEEL:
        UiScrollTo(&s->bar, s->bar.pos - WmWheelDelta() * ROW_H);
        break;
    default:
        break;
    }
}

static void store_key(WND *w, const KeyEvent *k)
{
    Store *s = w->user;
    GdiRect c = WmClientRect(w);
    set_bar(s, c);
    if (k->scancode == KEY_ESC && !k->extended) {            /* back out a step, then close */
        if (s->detail >= 0) go_back(s, c);
        else if (s->query[0]) { s->query[0] = 0; UiScrollTo(&s->bar, 0); }
        else WmDestroyWindow(w);
        return;
    }
    if (!k->extended && k->scancode == 0x3F) { catalog_refresh(s); return; }
    if (k->extended) {
        switch (k->scancode) {
        case KEY_UP:   UiScrollTo(&s->bar, s->bar.pos - ROW_H); break;
        case KEY_DOWN: UiScrollTo(&s->bar, s->bar.pos + ROW_H); break;
        case KEY_PGUP: UiScrollTo(&s->bar, s->bar.pos - s->bar.page); break;
        case KEY_PGDN: UiScrollTo(&s->bar, s->bar.pos + s->bar.page); break;
        case KEY_HOME: UiScrollTo(&s->bar, 0); break;
        case KEY_END:  UiScrollTo(&s->bar, s->bar.max); break;
        }
        return;
    }
    /* anything typed goes to the search box */
    if (k->ctrl || k->alt) return;
    size_t n = strlen(s->query);
    if (k->ch == '\b') {
        if (!n) { if (s->detail >= 0) go_back(s, c); return; }
        s->query[n - 1] = 0;
    } else if (k->ch >= 32 && k->ch < 127 && n < QUERY_MAX && (n || k->ch != ' ')) {
        s->query[n] = k->ch; s->query[n + 1] = 0;
    } else return;
    s->detail = -1;
    UiScrollTo(&s->bar, 0);
}

static void store_close(WND *w)
{
    Store *s = w->user;
    FetchEnd(s->op);
    FetchEnd(s->catalog_op);
    FetchEnd(s->media_op);
    pics_forget();
    if (s->unpack) SysLetGo(s->unpack);          /* let 7-Zip finish on its own */
    for (int i = 0; i < STORE_MAX_APPS; i++)     /* and the installers */
        if (s->setup[i]) SysLetGo(s->setup[i]);
    if (s->remover) SysLetGo(s->remover);        /* and winget removing a program */
    free(s);
    w->user = NULL;
}

/* -----------------------------------------------------------------------
 * The Terminal's "store ..." (store.exe), and /do
 * ----------------------------------------------------------------------- */
static int find_app(const char *name)
{
    for (int i = 0; i < N_APPS; i++)
        if (sc_equal(g_catalog[i].name, name)) return i;
    return -1;
}
static const char *said(const Store *s, int i) { return s->msg[i][0] ? s->msg[i] : "Started."; }

/* "install NAME": press the row's button as a click would (Get, or Install
 * once the file is in C:\Downloads).  The outcome lands in the serial log
 * as "[STORE] NAME: Installed ..." or "... Failed/Could not ..." */
static const char *do_install(Store *s, int i)
{
    if (installed(i) && !s->updating[i]) {
        UiLog("[STORE] %s: Installed already\n", g_catalog[i].name);
        return "Installed already.";
    }
    press(s, i);
    return said(s, i);
}

/* "update" alone lists what has one */
static const char *list_updates(void)
{
    static char out[250];
    int n = snprintf(out, sizeof(out), "Updates:"), count = 0;
    for (int i = 0; i < N_APPS && n < (int)sizeof(out) - 1; i++) {
        look(i);
        const char *have = app_update(&g_catalog[i]);
        if (have) n += snprintf(out + n, sizeof(out) - (size_t)n, "%s %s %s -> %s", count++ ? "," : "", g_catalog[i].name,
                                have, g_catalog[i].version);
    }
    return count ? out : "No updates.";
}

/* "update NAME": My apps' Update */
static const char *do_update(Store *s, int i)
{
    look(i);
    if (!app_update(&g_catalog[i])) {
        UiLog("[STORE] %s: No update\n", g_catalog[i].name);
        return "No update.";
    }
    update_start(s, i);
    return said(s, i);
}

/* "remove NAME": the app page's Remove; the outcome lands in the serial log
 * as "[STORE] NAME: Removed" or "... Could not ..." */
static const char *do_remove(Store *s, int i)
{
    look(i);
    if (!app_installed(&g_catalog[i])) return "It is not installed.";
    if (!can_remove(s, i)) return g_catalog[i].system ? "It is in the system folders: the Store does not remove it." : "Busy: try again in a moment.";
    remove_start(s, i);
    return said(s, i);
}

/* Do @cmd and say what came of it */
static const char *command(Store *s, const char *cmd)
{
    static const struct { const char *verb; const char *(*fn)(Store *s, int i); } verbs[] = {
        { "install ", do_install }, { "update ", do_update }, { "remove ", do_remove },
    };
    if (!strcmp(cmd, "close")) { s->closing = true; return "Closed the App Store."; }
    if (!strcmp(cmd, "open")) { memset(s->logged, 0xFF, sizeof(s->logged)); return "Opened the App Store."; }   /* log the view again */
    if (!strcmp(cmd, "updates")) { go_page(s, PG_UPDATES); return "Opened the App Store's app updates."; }
    if (!strcmp(cmd, "refresh")) { catalog_refresh(s); return s->catalog_msg; }
    if (!strcmp(cmd, "update")) return list_updates();
    for (int v = 0; v < 3; v++) {
        size_t n = strlen(verbs[v].verb);
        if (strncmp(cmd, verbs[v].verb, n)) continue;
        if (s->catalog_op) return "Wait for catalog refresh.";
        int i = find_app(cmd + n);
        return i < 0 ? "There is no such program in the App Store." : verbs[v].fn(s, i);
    }
    return "";
}

/* Another start of the App Store, or store.exe asking for something */
static void store_open(WND *w, const char *what)
{
    SysAsker who;
    char cmd[128];
    if (what[0] != '?') command(w->user, "open");
    else if (SysCommand(what, &who, cmd, sizeof(cmd))) SysAnswer(&who, command(w->user, cmd));
}

static bool store_tick(WND *w)
{
    Store *s = w->user;
    if (s->closing) { WmDestroyWindow(w); return false; }
    if (s->todo[0]) {
        char cmd[128];
        strcpy(cmd, s->todo);
        s->todo[0] = 0;
        command(s, cmd);
    }
    bool moved = UiScrollTick(&s->bar);       /* a held arrow or trough repeats */
    bool seen = look_on(s);
    bool catalog = catalog_tick(s);
    bool removed = remove_tick(s);
    bool download = dl_tick(s);
    if (queue_tick(s)) download = true;
    bool media = media_tick(s);
    return catalog || download || media || moved || removed || seen;
}

int main(int argc, char **argv)
{
    bool quiet = UiHasArg("quiet"), again = argc > 2 && !strcmp(argv[1], "/do");
    if (!again && WmActivateOpenWith(STORE_TITLE, "")) return 0;
    Store *s = calloc(1, sizeof(Store));
    if (!s) return 1;
    s->dl = s->detail = s->unpack_i = s->remove_i = -1;
    for (int i = 2; again && i < argc; i++) {
        size_t n = strlen(s->todo);
        snprintf(s->todo + n, sizeof(s->todo) - n, "%s%s", n ? " " : "", argv[i]);
    }
    catalog_load(s);
    s->media_want = true;                   /* fetch the pictures this PC lacks */
    WND *w = WmOpen(STORE_TITLE, 980, 640, UI_BG);
    if (!w) return 1;
    w->user     = s;
    w->on_paint = store_paint;
    w->on_mouse = store_mouse;
    w->on_key   = store_key;
    w->on_close = store_close;
    w->on_tick  = store_tick;
    w->on_open  = store_open;
    if (quiet) WmShowBehind(w); else WmShow(w);
    return WmRun();
}
