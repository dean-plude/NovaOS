/*
 * store.c — App Store: a catalog of open-source Windows programs that
 * NovaOS downloads to C:\Downloads and runs unmodified.
 *
 * The catalog is read from JSON (name, publisher, download URL, and where the
 * installed program ends up).  "Get" fetches the installer over HTTP(S)
 * with the same asynchronous network operations the Terminal's wget
 * uses, following redirects to signed download URLs and trying again
 * (from the catalog's address) after a failure that may pass: a timeout,
 * a dropped connection, a 5xx or 429 answer.  "Install" runs the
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
 * Explorer's).  The Updates page updates NovaOS itself from its update
 * channel (fs/update.c): check, download and stage, then restart.
 *
 * Runtimes (Mesa 3D, DXVK, .NET...) have no page of their own: a program's
 * "requires" names them, and Get or Install first fetches and installs
 * what is missing, one after another (the queue), then does its own part.
 */

#include "apps.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../net/net.h"
#include "../um/um.h"
#include "../fs/update.h"
#include "../fs/fsec.h"
#include "../wm/desktop.h"
#include "../gdi/png.h"

/* -----------------------------------------------------------------------
 * Catalog
 * ----------------------------------------------------------------------- */
#include "store_catalog.h"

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

/* -----------------------------------------------------------------------
 * State
 * ----------------------------------------------------------------------- */
enum { DL_NONE, DL_RESOLVE, DL_FETCH, DL_FAILED, DL_RETRY };

#define DL_ATTEMPTS 3              /* tries per download before "Failed" */

/* What a point of the window is on */
enum { HIT_NONE, HIT_BTN /* an app's button */, HIT_APP /* its row or card: opens its page */, HIT_NAV,
       HIT_REFRESH, HIT_BACK, HIT_UPD, HIT_REMOVE /* an app page's Remove */ };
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
    /* the one download in flight */
    int     dl;                    /* catalog index, or -1 */
    int     phase;
    NetOp  *op;
    UINT32  shown;                 /* bytes shown in the progress text */
    int     attempt;               /* 1..DL_ATTEMPTS */
    UINT64  retry_at;              /* DL_RETRY: when (ticks) */
    char    host[128], path[NET_URL_MAX], loc[NET_URL_MAX];
    UINT16  port;
    bool    https;
    int     redirects;
    char    msg[STORE_MAX_APPS][72];       /* per-app status line */
    bool    bad[STORE_MAX_APPS];           /* the status line reports a failure */
    /* 7-Zip unpacking an archive */
    UmProcess *unpack;
    int     unpack_i;              /* catalog index, or -1 */
    char    tar[RAMFS_PATH_MAX];   /* a .tar.gz's .tar: unpacked next, then deleted */
    bool    tar_layer;             /* 7-Zip is taking the .gz layer off */
    /* installers the Store started, until they end (setup_tick) */
    UmProcess *setup[STORE_MAX_APPS];
    /* the queue: what a program needs, installed one by one before the
     * program itself is fetched (or installed, after Install) */
    int     q[STORE_QUEUE_MAX];    /* catalog indices, the program last */
    int     qn, qpos;              /* 0: no queue */
    bool    q_install;             /* the program's own step is Install, not Get */
    bool    q_wait;                /* q[qpos] is being installed */
    /* My apps: Update fetches the catalog's newer version and installs it
     * over the old one; Remove runs winget uninstall */
    bool    updating[STORE_MAX_APPS];
    UmProcess *remover;            /* winget.exe removing remove_i */
    int     remove_i;
    /* the Updates page */
    UpdateStatus upd;              /* as last painted */
    NetOp  *catalog_op;
    int     catalog_phase, catalog_redirects;
    char    catalog_host[128], catalog_path[512], catalog_msg[96];
    UINT16  catalog_port;
    int     catalog_stage;         /* CAT_*: what the refresh is fetching */
    /* the badges' pictures (media_next): one fetch at a time */
    NetOp  *media_op;
    int     media_phase, media_redirects;
    int     media_i, media_kind;   /* the badge and which picture (0 icon, 1 screenshot) */
    char    media_host[128], media_path[512];
    UINT16  media_port;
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

static WND *g_store;               /* the one Store window */

/* -----------------------------------------------------------------------
 * Pictures: each badge's icon and screenshot, fetched from beside the
 * badges once (their names carry their content's hash) into
 * C:\Windows\AppStore\Media and decoded when first drawn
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
/* The cached file's name: the path with '/' as '-' ("icons-krita.0a1b2c3d4e.png") */
static void pic_name(const char *path, char *out, size_t cap)
{
    size_t n = 0;
    for (; path[n] && n + 1 < cap; n++) out[n] = path[n] == '/' ? '-' : path[n];
    out[n] = 0;
}
static RamNode *pic_file(const char *path)
{
    char name[128];
    pic_name(path, name, sizeof(name));
    RamNode *dir = RamfsResolve(NULL, STORE_MEDIA_DIR);
    RamNode *f = dir && dir->dir ? RamfsFind(dir, name) : NULL;
    return f && !f->dir ? f : NULL;
}
/* @a's icon (kind 0) or screenshot (1), or NULL: the letter tile and colour stay */
static GdiIcon *app_pic(const StoreApp *a, int kind)
{
    const StoreBadge *b = store_badge(g_store_badges, a->name);
    const char *path = b ? pic_path(b, kind) : NULL;
    if (!path) return NULL;
    int i = (int)(b - g_store_badges->badges);
    if (!(g_pic_tried[i] & (1u << kind))) {
        g_pic_tried[i] |= (UINT8)(1u << kind);
        RamNode *f = pic_file(path);
        if (f && f->size <= STORE_MEDIA_MAX && RamfsLoad(f)) g_pic[i][kind] = IconFromPng(f->data, f->size);
    }
    return g_pic[i][kind];
}

/* New badges: their pictures are looked for (and fetched) afresh */
static void media_reset(Store *s)
{
    pics_forget();
    if (!s) return;
    memset(s->media_failed, 0, sizeof(s->media_failed));
    s->media_pruned = false;
    s->media_want = true;
}

/* The badges the last refresh saved: the App Store shows them offline too */
static void badges_load(void)
{
    RamNode *f = RamfsResolve(NULL, STORE_BADGES_PATH);
    if (!f || f->dir || f->size > STORE_BADGES_MAX || !RamfsLoad(f)) return;
    StoreBadges *b = store_badges_parse(f->data, f->size);
    if (!b) { kprintf("[STORE] Badges: %s is invalid\n", STORE_BADGES_PATH); return; }
    kfree(g_store_badges); g_store_badges = b; g_badges_own = false;
    pics_forget();
    kprintf("[STORE] Badges: %d nightly results of %s (%s)\n", b->count, b->date, b->commit);
}

/* Show catalog @c: a schema 2 catalog carries its own badges; with a schema
 * 1 list the badges.json the last refresh saved stays (or is read again
 * when the badges came from the catalog going away) */
static void catalog_use(Store *s, StoreCatalog *c)
{
    if (c->schema == 2) {
        kfree(g_store_badges);
        g_store_badges = store_badges_of(c); g_badges_own = g_store_badges != NULL;
        media_reset(s);
        if (g_store_badges)
            kprintf("[STORE] Badges: %d nightly results of %s (%s)\n", g_store_badges->count, c->date, c->commit);
    } else if (g_badges_own || !g_store_badges) {
        if (g_badges_own) { kfree(g_store_badges); g_store_badges = NULL; g_badges_own = false; }
        badges_load();
        media_reset(s);
    }
    kfree(g_store_catalog); g_store_catalog = c;
}

/* Read the independently persisted catalog: the nightly run's (schema 2),
 * else the last list refreshed, else the image's copy, an offline fallback.
 * UI callbacks hold the file-system lock. */
static bool catalog_load(Store *s)
{
    const char *paths[] = { STORE_CATALOG2_PATH, STORE_CATALOG_PATH, STORE_DEFAULT_PATH };
    static const char *msgs[] = { "Using nightly catalog", "Using saved catalog", "Using offline catalog" };
    for (int i = 0; i < 3; i++) {
        RamNode *f = RamfsResolve(NULL, paths[i]);
        if (!f || f->dir || f->size > STORE_JSON_MAX || !RamfsLoad(f)) continue;
        StoreCatalog *c = store_catalog_parse(f->data, f->size);
        if (!c) continue;
        if (!g_badges_own) { kfree(g_store_badges); g_store_badges = NULL; }  /* (read afresh) */
        catalog_use(s, c);
        strcpy(s->catalog_msg, msgs[i]);
        kprintf("[STORE] Catalog: loaded %d apps from %s\n", N_APPS, paths[i]);
        return true;
    }
    strcpy(s->catalog_msg, "No valid catalog; refresh");
    return false;
}

static void catalog_end(Store *s, const char *msg)
{
    if (s->catalog_op) NetRelease(s->catalog_op);
    s->catalog_op = NULL; s->catalog_phase = DL_NONE;
    strncpy(s->catalog_msg, msg, sizeof(s->catalog_msg) - 1);
    s->catalog_msg[sizeof(s->catalog_msg) - 1] = 0;
    kprintf("[STORE] Catalog: %s\n", s->catalog_msg);
}
static bool catalog_target(Store *s, const char *url)
{
    bool https;
    return sc_text(url, 500) && !strchr(url, ' ') && !strncmp(url, "https://", 8) &&
           NetParseUrl(url, s->catalog_host, sizeof(s->catalog_host), &s->catalog_port,
                       s->catalog_path, sizeof(s->catalog_path), &https) && https;
}
static void catalog_fail(Store *s, const char *msg);
static void catalog_resolve(Store *s)
{
    s->catalog_phase = DL_RESOLVE;
    s->catalog_op = NetResolve(s->catalog_host);
    if (!s->catalog_op) catalog_fail(s, "Catalog: network busy");
}
/* Start the refresh's step @stage from @url */
static void catalog_step(Store *s, int stage, const char *url)
{
    if (s->catalog_op) NetRelease(s->catalog_op);
    s->catalog_op = NULL;
    s->catalog_stage = stage; s->catalog_redirects = 0;
    if (!catalog_target(s, url)) { catalog_fail(s, "Catalog URL must use HTTPS"); return; }
    catalog_resolve(s);
}
/* A failed step: without the nightly catalog the list comes from the
 * channel; during the badges fetch the new list is already in use */
static void catalog_fail(Store *s, const char *msg)
{
    if (s->catalog_stage == CAT_NIGHTLY) {
        kprintf("[STORE] Catalog: no nightly catalog; trying %s\n", STORE_CHANNEL);
        catalog_step(s, CAT_LIST, STORE_CHANNEL);
        return;
    }
    catalog_end(s, s->catalog_stage == CAT_BADGES ? "Catalog updated; badges kept" : msg);
}
static void catalog_refresh(Store *s)
{
    if (s->catalog_op) return;
    if (s->dl >= 0 || s->unpack || s->qn || setup_running(s)) { catalog_end(s, "Finish the app operation first"); return; }
    if (!NetAvailable()) { catalog_end(s, "Offline; keeping catalog"); return; }
    char url[512]; strcpy(url, STORE_CATALOG2_URL);
    int stage = CAT_NIGHTLY;
    RamNode *f = RamfsResolve(NULL, STORE_CHANNEL_PATH);
    if (f) {                       /* a channel of one's own: its list, as it is */
        stage = CAT_LIST;
        if (f->dir || !f->size || f->size >= sizeof(url) || !RamfsLoad(f) || memchr(f->data, 0, f->size)) {
            catalog_end(s, "Invalid catalog URL file"); return;
        }
        memcpy(url, f->data, f->size); url[f->size] = 0;
        size_t n = f->size;
        while (n && (url[n-1] == '\n' || url[n-1] == '\r' || url[n-1] == ' ')) url[--n] = 0;
    }
    if (!catalog_target(s, url)) { catalog_end(s, "Catalog URL must use HTTPS"); return; }
    s->down.kind = HIT_NONE;
    strcpy(s->catalog_msg, "Refreshing catalog...");
    catalog_step(s, stage, url);
}
/* Cache a validated response with a same-directory rename. Failed writes or
 * malformed downloads cannot replace the last usable catalog. */
static bool catalog_save(const char *name, const char *body, UINT32 len)
{
    RamNode *windows = RamfsResolve(NULL, "\\Windows");
    RamNode *dir = windows ? RamfsCreate(windows, "AppStore", true) : NULL;
    if (!dir) return false;
    char tmpname[32]; strcpy(tmpname, name); strcat(tmpname, ".tmp");
    RamNode *tmp = RamfsCreate(dir, tmpname, false);
    if (!tmp) return false;
    if (!RamfsWrite(tmp, body, len) || !RamfsRename(tmp, dir, name, true)) {
        RamfsDelete(tmp); return false;
    }
    return true;
}
static bool catalog_tick(Store *s)
{
    NetOp *op = s->catalog_op;
    if (!op) return false;
    UINT32 max = s->catalog_stage == CAT_BADGES ? STORE_BADGES_MAX : STORE_JSON_MAX;
    if (s->catalog_phase == DL_FETCH && op->len > max + 65536u) {
        catalog_fail(s, "Catalog too large; kept old list"); return true;
    }
    if (op->state == NET_PENDING) return false;
    if (op->state == NET_FAILED) { catalog_fail(s, "Refresh failed; keeping catalog"); return true; }
    if (s->catalog_phase == DL_RESOLVE) {
        NetIp ip = op->addr; NetRelease(op);
        s->catalog_op = NetHttpGetAddr(&ip, s->catalog_port, s->catalog_host, s->catalog_path, true);
        s->catalog_phase = DL_FETCH;
        if (!s->catalog_op) catalog_fail(s, "Catalog: network busy");
        return true;
    }
    const char *body; UINT32 len; char location[512];
    int status = NetHttpParse(op, &body, &len, location, sizeof(location));
    if (status >= 300 && status < 400 && location[0] && s->catalog_redirects++ < 8) {
        bool valid;
        if (location[0] == '/' && location[1] != '/' && sc_text(location, 500) && !strchr(location, ' ')) {
            strcpy(s->catalog_path, location); valid = true;
        } else valid = catalog_target(s, location);
        if (!valid) { catalog_fail(s, "Invalid catalog redirect"); return true; }
        NetRelease(op); s->catalog_op = NULL; catalog_resolve(s); return true;
    }
    if (status != 200) { catalog_fail(s, "Refresh failed; keeping catalog"); return true; }
    if (s->catalog_stage == CAT_BADGES) {
        StoreBadges *b = store_badges_parse(body, len);
        if (!b || !catalog_save("badges.json", body, len)) { kfree(b); catalog_fail(s, NULL); return true; }
        kfree(g_store_badges); g_store_badges = b; g_badges_own = false;
        media_reset(s);
        catalog_end(s, "Catalog and badges updated");
        kprintf("[STORE] Badges: %d nightly results of %s (%s)\n", b->count, b->date, b->commit);
        return true;
    }
    bool nightly = s->catalog_stage == CAT_NIGHTLY;
    StoreCatalog *c = store_catalog_parse(body, len);
    if (c && nightly && c->schema != 2) { kfree(c); c = NULL; }
    if (!c) { catalog_fail(s, "Invalid JSON; keeping catalog"); return true; }
    if (!catalog_save(nightly ? "catalog-2.json" : "catalog.json", body, len)) {
        kfree(c); catalog_fail(s, "Could not save; keeping catalog"); return true;
    }
    if (!nightly) {                /* the list now shown replaces the nightly one on disk too */
        RamNode *old = RamfsResolve(NULL, STORE_CATALOG2_PATH);
        if (old && !old->dir) RamfsDelete(old);
    }
    catalog_use(s, c);
    memset(s->msg, 0, sizeof(s->msg)); memset(s->bad, 0, sizeof(s->bad));
    s->down.kind = HIT_NONE; s->detail = -1; UiScrollTo(&s->bar, 0); memset(s->logged, 0xFF, sizeof(s->logged));
    kprintf("[STORE] Catalog: now %d apps (schema %d)\n", N_APPS, c->schema);
    if (c->schema == 2) {          /* its own badges came with it */
        char m[96];
        if (c->date) ksnprintf(m, sizeof(m), "Catalog and badges updated (nightly tests of %s)", c->date);
        else strcpy(m, "Catalog updated");
        catalog_end(s, m);
        return true;
    }
    /* then the nightly corpus's badges for it */
    strcpy(s->catalog_msg, "Fetching nightly badges...");
    catalog_step(s, CAT_BADGES, STORE_BADGES_URL);
    return true;
}

/* Delete the cached pictures no badge names any more (older nights') */
static void media_prune(void)
{
    RamNode *dir = RamfsResolve(NULL, STORE_MEDIA_DIR);
    if (!dir || !dir->dir || !g_store_badges) return;
    for (RamNode *f = dir->child, *next; f; f = next) {
        next = f->next;
        bool named = false;
        for (int i = 0; i < g_store_badges->count && !named; i++)
            for (int k = 0; k < 2 && !named; k++) {
                const char *p = pic_path(&g_store_badges->badges[i], k);
                char name[128];
                if (p) { pic_name(p, name, sizeof(name)); named = !strcmp(name, f->name); }
            }
        if (!named && !f->dir) RamfsDelete(f);
    }
}
/* Start fetching the next picture this PC lacks: the open app page's
 * screenshot first, then every icon, then every screenshot */
static void media_next(Store *s)
{
    if (s->media_op || !g_store_badges || !NetAvailable()) return;
    int want_i = -1, want_k = 0;
    const StoreBadge *open = s->detail >= 0 && s->detail < N_APPS ? store_badge(g_store_badges, g_catalog[s->detail].name) : NULL;
    for (int pass = 0; pass < 3 && want_i < 0; pass++)
        for (int i = 0; i < g_store_badges->count && want_i < 0; i++) {
            const StoreBadge *b = &g_store_badges->badges[i];
            int k = pass ? pass - 1 : 1;
            if (!pass && b != open) continue;
            const char *p = pic_path(b, k);
            if (p && !(s->media_failed[i] & (1u << k)) && !pic_file(p)) { want_i = i; want_k = k; }
        }
    if (want_i < 0) {
        if (!s->media_pruned) { s->media_pruned = true; media_prune(); }
        return;
    }
    char url[sizeof(STORE_MEDIA_BASE) + 128];
    bool https;
    ksnprintf(url, sizeof(url), "%s%s", STORE_MEDIA_BASE, pic_path(&g_store_badges->badges[want_i], want_k));
    s->media_i = want_i; s->media_kind = want_k; s->media_redirects = 0;
    if (!NetParseUrl(url, s->media_host, sizeof(s->media_host), &s->media_port, s->media_path,
                     sizeof(s->media_path), &https) || !https) {
        s->media_failed[want_i] |= (UINT8)(1u << want_k); s->media_want = true; return;
    }
    s->media_phase = DL_RESOLVE;
    s->media_op = NetResolve(s->media_host);
}
/* Keep a fetched picture: written beside, then renamed over */
static bool media_save(const char *path, const char *body, UINT32 len)
{
    RamNode *windows = RamfsResolve(NULL, "\\Windows");
    RamNode *store = windows ? RamfsCreate(windows, "AppStore", true) : NULL;
    RamNode *dir = store ? RamfsCreate(store, "Media", true) : NULL;
    if (!dir) return false;
    char name[128], tmpname[136];
    pic_name(path, name, sizeof(name));
    ksnprintf(tmpname, sizeof(tmpname), "%s.tmp", name);
    RamNode *tmp = RamfsCreate(dir, tmpname, false);
    if (!tmp) return false;
    if (!RamfsWrite(tmp, body, len) || !RamfsRename(tmp, dir, name, true)) { RamfsDelete(tmp); return false; }
    return true;
}
/* The picture fetch's next step; true when the window should be painted again */
static bool media_tick(Store *s)
{
    NetOp *op = s->media_op;
    if (!op) {
        if (s->media_want) { s->media_want = false; media_next(s); }
        return false;
    }
    if (op->state == NET_PENDING && !(s->media_phase == DL_FETCH && op->len > STORE_MEDIA_MAX + 65536u)) return false;
    bool ok = false, again = false;
    if (op->state == NET_DONE && s->media_phase == DL_RESOLVE) {
        NetIp ip = op->addr; NetRelease(op);
        s->media_op = NetHttpGetAddr(&ip, s->media_port, s->media_host, s->media_path, true);
        s->media_phase = DL_FETCH;
        if (s->media_op) return false;
        op = NULL;                                     /* (network busy: this picture fails) */
    } else if (op->state == NET_DONE) {
        const char *body; UINT32 len; char location[512]; bool https;
        int status = NetHttpParse(op, &body, &len, location, sizeof(location));
        if (status >= 300 && status < 400 && location[0] && s->media_redirects++ < 4 &&
            NetParseUrl(location, s->media_host, sizeof(s->media_host), &s->media_port, s->media_path,
                        sizeof(s->media_path), &https) && https) again = true;
        else if (status == 200 && len <= STORE_MEDIA_MAX && PngIsPng(body, len))
            ok = media_save(pic_path(&g_store_badges->badges[s->media_i], s->media_kind), body, len);
    }
    if (op) NetRelease(op);
    s->media_op = NULL;
    if (again) { s->media_phase = DL_RESOLVE; s->media_op = NetResolve(s->media_host); if (s->media_op) return false; }
    if (ok) {
        g_pic_tried[s->media_i] &= (UINT8)~(1u << s->media_kind);   /* decode it at the next paint */
        kprintf("[STORE] Picture: %s\n", pic_path(&g_store_badges->badges[s->media_i], s->media_kind));
    } else s->media_failed[s->media_i] |= (UINT8)(1u << s->media_kind);
    s->media_want = true;
    return ok;
}

/* Walk the '\'-separated @path from @n; a component ending in '*' matches
 * the first folder with that prefix, and a "**" component any folders */
static RamNode *walk(RamNode *n, const char *p, int depth)
{
    while (*p == '\\') p++;
    if (!n) return NULL;
    if (!*p) return n;
    char comp[RAMFS_NAME_MAX];
    int len = 0;
    while (p[len] && p[len] != '\\' && len < (int)sizeof(comp) - 1) { comp[len] = p[len]; len++; }
    comp[len] = '\0';
    const char *rest = p + len;
    if (!strcmp(comp, "**")) {
        RamNode *r = walk(n, rest, depth);                /* no folder at all */
        for (RamNode *c = n->child; !r && c && depth < 6; c = c->next)
            if (c->dir) r = walk(c, p, depth + 1);        /* or one more, then again */
        return r;
    }
    if (len && comp[len - 1] == '*') {
        comp[--len] = '\0';
        for (RamNode *c = n->child; c; c = c->next)
            if (c->dir && !strncmp(c->name, comp, (size_t)len)) {
                RamNode *r = walk(c, rest, depth);
                if (r) return r;
            }
        return NULL;
    }
    return walk(RamfsFind(n, comp), rest, depth);
}

/* The installed program's file (see StoreApp.exe) */
static RamNode *installed_exe(const StoreApp *a)
{
    if (!a->exe) return NULL;
    RamNode *n = walk(a->exe[0] == '\\' ? RamfsRoot() : RamfsResolve(NULL, "\\Programs"), a->exe, 0);
    return n && !n->dir ? n : NULL;
}

static RamNode *downloaded_file(const StoreApp *a)
{
    char path[RAMFS_PATH_MAX];
    ksnprintf(path, sizeof(path), "\\Downloads\\%s", a->file);
    RamNode *n = RamfsResolve(NULL, path);
    return n && !n->dir ? n : NULL;
}

/* -----------------------------------------------------------------------
 * What is installed, and which version: the record winget.exe keeps too
 * (HKLM\SOFTWARE\NovaOS\WinGet\Packages\<id>, store_catalog.h), so that
 * "winget list" and "winget upgrade" see what the Store installed and the
 * Store sees what winget installed
 * ----------------------------------------------------------------------- */
static void app_key(const StoreApp *a, char *out, int cap)
{
    char id[130];
    store_app_id(a, id, sizeof(id));
    ksnprintf(out, (size_t)cap, "Machine\\" STORE_PACKAGES_KEY "\\%s", id);
}
/* The version installed, as last recorded; false if none is */
static bool installed_version(const StoreApp *a, char *out, int cap)
{
    char key[200];
    app_key(a, key, sizeof(key));
    return um_registry_get_sz(key, "Version", out, cap) && out[0];
}
/* @a was installed (or updated) from the catalog: its record, as winget's
 * own install writes it */
static void record_install(const StoreApp *a)
{
    char key[200], loc[RAMFS_PATH_MAX] = "";
    app_key(a, key, sizeof(key));
    if (a->kind == KIND_ARCHIVE) ksnprintf(loc, sizeof(loc), a->system ? "C:\\Windows\\System32" : "C:\\Programs\\%s", a->dest);
    else if (a->kind == KIND_PORTABLE) ksnprintf(loc, sizeof(loc), "C:\\Downloads\\%s", a->file);
    um_registry_set_sz(key, "Name", a->name);
    um_registry_set_sz(key, "Publisher", a->publisher);
    um_registry_set_sz(key, "Version", a->version ? a->version : "Unknown");
    um_registry_set_sz(key, "Source", "novaos");
    um_registry_set_sz(key, "InstallerType", a->kind == KIND_ARCHIVE ? "archive" : a->kind == KIND_PORTABLE ? "portable" : "setup");
    um_registry_set_sz(key, "InstallLocation", loc);
}

static void set_msg(Store *s, int i, const char *m)
{
    s->bad[i] = !strncmp(m, "Failed", 6) || !strncmp(m, "Could not", 9);
    if (!strncmp(m, "Installed", 9)) {             /* (an update too) */
        record_install(&g_catalog[i]);
        s->updating[i] = false;
    } else if (s->bad[i]) s->updating[i] = false;
    if (s->bad[i] || !strncmp(m, "Installed", 9) || !strncmp(m, "Downloaded", 10) || !strcmp(m, "Removed"))   /* the outcome, for the serial log */
        kprintf("[STORE] %s: %s\n", g_catalog[i].name, m);
    strncpy(s->msg[i], m, sizeof(s->msg[i]) - 1);
    s->msg[i][sizeof(s->msg[i]) - 1] = '\0';
}

/* -----------------------------------------------------------------------
 * Downloading
 * ----------------------------------------------------------------------- */
static void dl_fail(Store *s, const char *why)
{
    char m[72];
    kprintf("[STORE] Download of %s from %s (attempt %d of %d) failed: %s\n",
            g_catalog[s->dl].name, s->host, s->attempt, DL_ATTEMPTS, why);
    ksnprintf(m, sizeof(m), "Failed: %s", why);
    set_msg(s, s->dl, m);
    if (s->op) NetRelease(s->op);
    s->op = NULL;
    s->phase = DL_NONE;
    s->dl = -1;
}

/* A failure that may pass (the network or the server, not the file):
 * start over from the catalog's address a little later, up to
 * DL_ATTEMPTS times, else fail with @why */
static void dl_retry(Store *s, const char *why)
{
    if (s->attempt >= DL_ATTEMPTS) { dl_fail(s, why); return; }
    kprintf("[STORE] Download of %s from %s (attempt %d of %d) failed: %s; trying again\n",
            g_catalog[s->dl].name, s->host, s->attempt, DL_ATTEMPTS, why);
    if (s->op) NetRelease(s->op);
    s->op = NULL;
    s->phase = DL_RETRY;
    s->retry_at = sched_ticks() + (UINT64)s->attempt * 300;     /* 3 s, then 6 s */
    s->attempt++;
    char m[72];
    ksnprintf(m, sizeof(m), "%s; trying again (%d of %d)...", why, s->attempt, DL_ATTEMPTS);
    set_msg(s, s->dl, m);
}

/* Is a failed network operation's @error worth another try?  Not when
 * the certificate is wrong or the file can't be held. */
static bool dl_transient(const char *error)
{
    static const char *const never[] = { "ertificate", "too large", "Out of memory", "too long", "not available" };
    for (unsigned i = 0; i < sizeof(never) / sizeof(never[0]); i++)
        if (strstr(error, never[i])) return false;
    return true;
}

static bool dl_target(Store *s, const char *url)
{
    return NetParseUrl(url, s->host, sizeof(s->host), &s->port, s->path, sizeof(s->path), &s->https);
}

static void dl_resolve(Store *s)
{
    s->op = NetResolve(s->host);
    s->phase = DL_RESOLVE;
    if (!s->op) dl_fail(s, "the network is busy");
}

/* (Re)start the download at the catalog's address */
static void dl_begin(Store *s)
{
    s->redirects = 0;
    s->shown = 0;
    set_msg(s, s->dl, s->attempt > 1 ? "Connecting again..." : "Connecting...");
    if (!dl_target(s, g_catalog[s->dl].url)) { dl_fail(s, "bad download address"); return; }
    dl_resolve(s);
}

/* Follow a redirect to @loc: an absolute URL, "//host/path" (this
 * scheme), "/path" (this server) or a path relative to this one */
static bool dl_redirect(Store *s, const char *loc)
{
    static char url[NET_URL_MAX + 8];               /* (the window thread's) */
    if (loc[0] == '/' && loc[1] == '/') {
        ksnprintf(url, sizeof(url), "%s:%s", s->https ? "https" : "http", loc);
        return strlen(url) < NET_URL_MAX && dl_target(s, url);
    }
    if (strstr(loc, "://")) return dl_target(s, loc);
    if (loc[0] == '/') {
        if (strlen(loc) >= sizeof(s->path)) return false;
        strcpy(s->path, loc);
        return true;
    }
    char *q = strchr(s->path, '?');                 /* the path's own folder */
    if (q) *q = '\0';
    char *slash = strrchr(s->path, '/');
    size_t keep = slash ? (size_t)(slash - s->path) + 1 : 0;
    if (keep + strlen(loc) >= sizeof(s->path)) return false;
    strcpy(s->path + keep, loc);
    return true;
}

static void dl_start(Store *s, int i)
{
    if (s->catalog_op) { set_msg(s, i, "Wait for catalog refresh"); return; }
    if (s->dl >= 0) { set_msg(s, i, "Another download is in progress"); return; }
    if (!NetAvailable()) { set_msg(s, i, "Failed: no network connection"); return; }
    if ((UINT64)g_catalog[i].size_mb * 1024 * 1024 > NET_HTTP_MAX) {
        char m[64];
        ksnprintf(m, sizeof(m), "Too large for this build (limit %u MB)", (unsigned)(NET_HTTP_MAX >> 20));
        set_msg(s, i, m);
        return;
    }
    s->dl = i;
    s->attempt = 1;
    dl_begin(s);
}

static void dl_cancel(Store *s)
{
    if (s->dl < 0) return;
    set_msg(s, s->dl, "");
    s->updating[s->dl] = false;
    if (s->op) NetRelease(s->op);
    s->op = NULL;
    s->phase = DL_NONE;
    s->dl = -1;
}

static void run_file(Store *s, int i, RamNode *f);
static void dl_done(Store *s)
{
    const StoreApp *a = &g_catalog[s->dl];
    const char *body;
    UINT32 blen;
    char *loc = s->loc;
    int status = NetHttpParse(s->op, &body, &blen, loc, sizeof(s->loc));
    if (!status) { dl_retry(s, "unreadable response"); return; }

    if (status >= 300 && status < 400 && loc[0]) {
        if (s->redirects >= 8) { dl_fail(s, "too many redirects"); return; }
        NetRelease(s->op);
        s->op = NULL;
        s->redirects++;
        if (strlen(loc) >= sizeof(s->loc) - 1) { dl_fail(s, "redirect address too long"); return; }
        if (!dl_redirect(s, loc)) { dl_fail(s, "bad redirect"); return; }
        dl_resolve(s);
        return;
    }
    if (status != 200) {
        char m[48];
        ksnprintf(m, sizeof(m), "%s replied %d", s->host, status);
        if (status == 408 || status == 429 || status >= 500) dl_retry(s, m);
        else dl_fail(s, m);
        return;
    }
    RamNode *dir = RamfsResolve(NULL, "\\Downloads");
    if (!dir) dir = RamfsCreate(RamfsResolve(NULL, "\\"), "Downloads", true);
    RamNode *f = dir ? RamfsFind(dir, a->file) : NULL;
    if (!f && dir) f = RamfsCreate(dir, a->file, false);
    if (f && !f->dir && !RamfsFits(f, blen)) { dl_fail(s, "not enough space on drive C:"); return; }
    if (!f || f->dir || !RamfsWrite(f, body, blen)) { dl_fail(s, "could not save the file"); return; }
    char sz[24], m[64];
    AppFormatSize(blen, sz, sizeof(sz));
    ksnprintf(m, sizeof(m), "Downloaded %s to C:\\Downloads", sz);
    set_msg(s, s->dl, m);
    AppNoteRecentFile(f);
    NetRelease(s->op);
    s->op = NULL;
    s->phase = DL_NONE;
    int i = s->dl;
    s->dl = -1;
    if (s->updating[i]) {                           /* an update: installed over the old version at once */
        if (a->kind == KIND_PORTABLE) set_msg(s, i, "Installed");
        else run_file(s, i, f);
    }
}

static bool unpack_tick(Store *s);
static bool setup_tick(Store *s);
static bool remove_tick(Store *s);
static bool upd_changed(const Store *s);
static bool queue_tick(Store *s);

/* The download in flight and 7-Zip's unpacking: true if a row changed */
static bool dl_tick(Store *s)
{
    bool changed = unpack_tick(s);
    if (setup_tick(s)) changed = true;
    if (s->dl >= 0 && s->phase == DL_RETRY) {
        if (sched_ticks() < s->retry_at) return changed;
        dl_begin(s);
        return true;
    }
    if (s->dl < 0 || !s->op) return changed;
    NetOp *op = s->op;
    if (s->phase == DL_RESOLVE) {
        if (op->state == NET_PENDING) return false;
        if (op->state == NET_FAILED) {
            char m[72];
            ksnprintf(m, sizeof(m), "could not find %s (%s)", s->host, op->error[0] ? op->error : "no answer");
            dl_retry(s, m);
            return true;
        }
        NetIp ip = op->addr;
        NetRelease(op);
        s->op = NetHttpGetAddr(&ip, s->port, s->host, s->path, s->https);
        s->phase = DL_FETCH;
        if (!s->op) { dl_fail(s, "the network is busy"); return true; }
        set_msg(s, s->dl, "Downloading...");
        return true;
    }
    if (s->phase == DL_FETCH) {
        if (op->state == NET_PENDING) {
            /* progress: the bytes received so far, refreshed every 64 KB */
            if (op->len - s->shown < 64 * 1024) return false;
            s->shown = op->len;
            char sz[24], m[64];
            AppFormatSize(op->len, sz, sizeof(sz));
            ksnprintf(m, sizeof(m), "Downloading... %s", sz);
            set_msg(s, s->dl, m);
            return true;
        }
        if (op->state == NET_FAILED) {
            char why[sizeof(op->error)];                /* (op goes before the message is made) */
            strcpy(why, op->error[0] ? op->error : "connection lost");
            if (dl_transient(why)) dl_retry(s, why); else dl_fail(s, why);
        } else dl_done(s);
        return true;
    }
    return false;
}

static bool store_tick(WND *w)
{
    Store *s = w->user;
    if (!s) return false;
    bool moved = UiScrollTick(&s->bar);       /* a held arrow or trough repeats */
    bool upd = s->page == PG_UPDATES && s->detail < 0 && !s->query[0] && upd_changed(s);
    bool catalog = catalog_tick(s);
    bool removed = remove_tick(s);
    bool download = dl_tick(s);
    if (queue_tick(s)) download = true;
    bool media = media_tick(s);
    return catalog || download || media || moved || upd || removed;
}

/* -----------------------------------------------------------------------
 * Running
 * ----------------------------------------------------------------------- */
static void failed_msg(Store *s, int i, const char *m)
{
    set_msg(s, i, m);
    s->bad[i] = true;
}

/* The machine a PE file is built for (0x8664 x64, 0x14C x86), 0 if not a PE */
static UINT16 pe_machine(RamNode *f)
{
    if (!RamfsLoad(f)) return 0;
    const UINT8 *d = (const UINT8 *)f->data;
    if (!d || f->size < 0x40 || d[0] != 'M' || d[1] != 'Z') return 0;
    UINT32 pe = (UINT32)(d[0x3C] | d[0x3D] << 8 | d[0x3E] << 16 | (UINT32)d[0x3F] << 24);
    if (pe > f->size - 6 || memcmp(d + pe, "PE\0\0", 4)) return 0;
    return (UINT16)(d[pe + 4] | d[pe + 5] << 8);
}

/* Start a downloaded installer; setup_tick() reports how it ended */
static void spawn(Store *s, int i, RamNode *exe, const char *cmdline, RamNode *cwd)
{
    char err[160];
    UmProcess *p = UmSpawnElevated(exe, cmdline, cwd, NULL, err, sizeof(err));
    if (!p) {
        char m[96];
        ksnprintf(m, sizeof(m), "Could not start: %s", err);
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
        UINT32 status = 0;
        char why[96] = "";
        if (!s->setup[i] || !UmHasExited(s->setup[i], &status, why, sizeof(why))) continue;
        UmRelease(s->setup[i]);
        s->setup[i] = NULL;
        changed = true;
        const StoreApp *a = &g_catalog[i];
        char m[96];
        if (a->exe ? installed_exe(a) != NULL : (status == 0 || status == 3010 || status == 1641)) {
            set_msg(s, i, "Installed");
        } else if (why[0]) {
            ksnprintf(m, sizeof(m), "Could not install: setup %s", why);
            failed_msg(s, i, m);
        } else if (status) {
            ksnprintf(m, sizeof(m), "Could not install: setup stopped with code %u", (unsigned)status);
            failed_msg(s, i, m);
        } else {
            kprintf("[STORE] %s: Setup closed without installing it\n", a->name);
            set_msg(s, i, "Setup closed without installing it");
        }
    }
    return changed;
}

static bool ends_with(const char *name, const char *ext)
{
    int n = (int)strlen(name), e = (int)strlen(ext);
    if (n < e) return false;
    for (int i = 0; i < e; i++)
        if ((name[n - e + i] | 0x20) != (ext[i] | 0x20)) return false;
    return true;
}

/* Unpack an archive (or a 7-Zip self-extracting installer) into
 * C:\Programs\<dest> with 7-Zip's command-line program */
static void unpack(Store *s, int i, RamNode *f)
{
    const StoreApp *a = &g_catalog[i];
    if (s->unpack) { set_msg(s, i, "Another download is being unpacked"); return; }
    RamNode *z = RamfsResolve(NULL, "\\Programs\\7-Zip\\7z.exe");
    if (!z) { failed_msg(s, i, "Could not unpack: get 7-Zip first (Utilities)"); return; }
    char path[RAMFS_PATH_MAX], cmd[2 * RAMFS_PATH_MAX + 640], err[160];
    RamfsPath(f, path, sizeof(path));
    s->tar_layer = ends_with(f->name, ".tar.gz") || ends_with(f->name, ".tgz") ||
                   ends_with(f->name, ".tar.zst") || ends_with(f->name, ".tzst");
    if (s->tar_layer) {
        /* 7-Zip takes one layer at a time: the .tar beside the download first */
        char dir[RAMFS_PATH_MAX];
        RamfsPath(f->parent, dir, sizeof(dir));
        ksnprintf(cmd, sizeof(cmd), "7z x \"%s\" \"-o%s\" -y", path, dir);
        ksnprintf(s->tar, sizeof(s->tar), "%s\\%s", dir + 2, f->name);
        int n = (int)strlen(s->tar);                        /* x.tar.gz, x.tar.zst -> x.tar; x.tgz, x.tzst -> x.tar */
        if (ends_with(s->tar, ".tgz")) strcpy(s->tar + n - 2, "ar");
        else if (ends_with(s->tar, ".tzst")) strcpy(s->tar + n - 4, "ar");
        else if (ends_with(s->tar, ".zst")) s->tar[n - 4] = '\0';
        else s->tar[n - 3] = '\0';
    } else {
        int n = ksnprintf(cmd, sizeof(cmd), "7z x \"%s\" \"-oC:\\Programs\\%s\" -y", path, a->dest);
        for (const char *c = a->system; c && *c && n < (int)sizeof(cmd) - 2; ) {   /* the files, less any ">name" */
            if (*c == '>') { while (*c && *c != ' ') c++; continue; }
            if (c == a->system) cmd[n++] = ' ';
            cmd[n++] = *c++;
        }
        cmd[n] = '\0';
    }
    UmProcess *p = UmSpawnElevated(z, cmd, f->parent, NULL, err, sizeof(err));
    if (!p) {
        char m[96];
        ksnprintf(m, sizeof(m), "Could not start 7-Zip: %s", err);
        failed_msg(s, i, m);
        return;
    }
    s->unpack = p;
    s->unpack_i = i;
    set_msg(s, i, "Unpacking with 7-Zip...");
}

/* An archive of system files unpacked: move them into System32 (x64\...)
 * and SysWOW64 (x86\..., Win32\...), replacing older copies, as an
 * installer would */
static void move_system_files(const StoreApp *a)
{
    char list[512];
    strncpy(list, a->system, sizeof(list) - 1);
    list[sizeof(list) - 1] = '\0';
    for (char *f = list, *next; f && *f; f = next) {
        next = strchr(f, ' ');
        if (next) *next++ = '\0';
        char *as = strchr(f, '>');                          /* "path>name": installed as name */
        if (as) *as++ = '\0';
        char path[RAMFS_PATH_MAX];
        ksnprintf(path, sizeof(path), "\\Programs\\%s\\%s", a->dest, f);
        RamNode *n = RamfsResolve(NULL, path);
        const char *leaf = strrchr(f, '\\');
        bool x86 = !strncmp(f, "x86\\", 4) || !strncmp(f, "x32\\", 4) || strstr(f, "\\x86\\") || strstr(f, "\\x32\\")
                || strstr(f, "\\Win32\\");                  /* (OpenAL Soft's bin\Win32) */
        const char *sys = x86 ? "\\Windows\\SysWOW64" : "\\Windows\\System32";
        RamNode *dir = RamfsResolve(NULL, sys);
        if (!n || n->dir || !leaf || !dir) continue;
        const char *name = as ? as : leaf + 1;
        if (!RamfsRename(n, dir, name, true)) {
            kprintf("[STORE] Could not move %s into the system folder\n", path);
            continue;
        }
        if (strstr(name, "_icd.") && ends_with(name, ".json")) {   /* a Vulkan driver, as its installer registers it */
            char reg[RAMFS_PATH_MAX];
            ksnprintf(reg, sizeof(reg), "C:%s\\%s", sys, name);
            um_registry_set_dword(x86 ? "Machine\\SOFTWARE\\WOW6432Node\\Khronos\\Vulkan\\Drivers"   /* 32-bit loaders' view */
                                      : "Machine\\SOFTWARE\\Khronos\\Vulkan\\Drivers", reg, 0);
        }
    }
    RamNode *top = RamfsResolve(NULL, "\\Programs");
    RamNode *d = top ? RamfsFind(top, a->dest) : NULL;     /* the emptied folders */
    for (RamNode *c = d ? d->child : NULL, *nx; c; c = nx) {
        nx = c->next;
        for (RamNode *g = c->dir ? c->child : NULL, *gn; g; g = gn) {
            gn = g->next;
            if (g->dir && !g->child) RamfsDelete(g);
        }
        if (c->dir && !c->child) RamfsDelete(c);
    }
    if (d && !d->child) RamfsDelete(d);
}

/* The program's "path" folder added to the system Path, as Git for
 * Windows' own installer adds Git\cmd: programs started from now on find
 * it by name.  Kept when it is there already (in any case, with or
 * without a closing backslash) */
#define ENV_KEY "Machine\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment"
#define PATH_MAX_CHARS 1000                                 /* (what a new process's environment takes of it) */
static UINT16 wfold(UINT16 c) { return c >= 'A' && c <= 'Z' ? (UINT16)(c + 32) : c; }
static void add_to_path(const StoreApp *a)
{
    if (!a->path) return;
    UINT16 old[1024], dir[RAMFS_PATH_MAX];
    UINT32 type = 2;                                        /* REG_EXPAND_SZ, as Windows keeps it */
    int len = um_registry_get_value(ENV_KEY, "Path", &type, old, (int)sizeof(old) - 2);
    if (len > (int)sizeof(old) - 2 || (len >= 0 && type != 1 && type != 2)) {
        kprintf("[STORE] Left the system Path as it is: it is not a short text\n");
        return;
    }
    if (len < 0) { len = 0; type = 2; }
    int n = len / 2;
    while (n > 0 && !old[n - 1]) n--;                       /* (its closing NUL) */
    char d[RAMFS_PATH_MAX];
    ksnprintf(d, sizeof(d), "C:\\Programs\\%s", a->path);
    int dn = 0;
    for (; d[dn]; dn++) dir[dn] = (UINT8)d[dn];
    for (int i = 0; i <= n;) {                              /* there already? */
        int j = i;
        while (j < n && old[j] != ';') j++;
        int e = j;
        if (e > i && old[e - 1] == '\\') e--;
        bool same = e - i == dn;
        for (int k = 0; same && k < dn; k++) same = wfold(old[i + k]) == wfold(dir[k]);
        if (same) return;
        i = j + 1;
    }
    bool sep = n > 0 && old[n - 1] != ';';
    if (n + sep + dn > PATH_MAX_CHARS) {
        kprintf("[STORE] The system Path is too long to add %s\n", d);
        return;
    }
    if (sep) old[n++] = ';';
    for (int k = 0; k < dn; k++) old[n++] = dir[k];
    old[n++] = 0;
    um_registry_set_value(ENV_KEY, "Path", type, old, (UINT32)n * 2);
    kprintf("[STORE] Added %s to the system Path\n", d);
}

/* A running unpack finished: did it produce the program? */
static bool unpack_tick(Store *s)
{
    if (!s->unpack) return false;
    UINT32 status = 0;
    char why[96] = "";
    if (!UmHasExited(s->unpack, &status, why, sizeof(why))) return false;
    UmRelease(s->unpack);
    s->unpack = NULL;
    int i = s->unpack_i;
    s->unpack_i = -1;
    const StoreApp *a = &g_catalog[i];
    if (s->tar_layer) {                                     /* the .gz layer is off: now the .tar */
        RamNode *t = status == 0 ? RamfsResolve(NULL, s->tar) : NULL;
        if (t && !t->dir) {
            unpack(s, i, t);
            if (s->unpack) return true;
            RamfsDelete(t);
            s->tar[0] = '\0';
            return true;                                    /* unpack() said why */
        }
    } else if (s->tar[0]) {
        RamNode *t = RamfsResolve(NULL, s->tar);
        if (t && !t->dir) RamfsDelete(t);
    }
    s->tar_layer = false;
    s->tar[0] = '\0';
    if (a->system && status == 0) move_system_files(a);
    /* 7-Zip's exit codes: 0 done, 1 warnings, 2 and up a file it could not
     * write (Firefox's xul.dll with memory short: the program is there but
     * cut off) */
    if (status <= 1 && (installed_exe(a) || (!a->exe && status == 0))) {
        char m[96];
        if (a->system) ksnprintf(m, sizeof(m), "Installed in C:\\Windows\\System32");
        else           ksnprintf(m, sizeof(m), "Installed in C:\\Programs\\%s", a->dest);
        /* An unpacked (portable) program keeps its settings beside it, as
         * ShareX's Portable file says to: its folder is the user's to write,
         * as its own installer's users-modify would make it (UAC) */
        char dir[RAMFS_PATH_MAX];
        ksnprintf(dir, sizeof(dir), "\\Programs\\%s", a->dest);
        RamNode *d = a->system ? NULL : RamfsResolve(NULL, dir);
        if (d && d->dir) FsecShareFolder(d);
        add_to_path(a);
        set_msg(s, i, m);
    } else {
        char m[96];
        if (why[0]) ksnprintf(m, sizeof(m), "Could not unpack: 7-Zip %s", why);
        else        ksnprintf(m, sizeof(m), "Could not unpack: 7-Zip stopped with code %u", (unsigned)status);
        failed_msg(s, i, m);
    }
    return true;
}

/* Install a downloaded file: 64-bit installers run, .msi packages go to
 * Windows Installer, archives are unpacked */
static void run_file(Store *s, int i, RamNode *f)
{
    if (!f) return;
    const StoreApp *a = &g_catalog[i];
    if (a->kind == KIND_ARCHIVE) { unpack(s, i, f); return; }
    if (ends_with(f->name, ".msi")) {
        /* (followed to its end as a setup is, so a package without a
         * program file, a runtime such as Wine Mono, is known installed) */
        RamNode *msiexec = RamfsResolve(NULL, "\\Windows\\System32\\msiexec.exe");
        if (!msiexec) { failed_msg(s, i, "Could not start: Windows Installer is missing"); return; }
        char path[RAMFS_PATH_MAX], cmd[RAMFS_PATH_MAX + 32];
        RamfsPath(f, path, sizeof(path));
        ksnprintf(cmd, sizeof(cmd), "msiexec /i \"%s\"", path);
        spawn(s, i, msiexec, cmd, f->parent);
        return;
    }
    UINT16 m = pe_machine(f);                   /* 64-bit, or 32-bit (WoW64) */
    if (m != 0x8664 && m != 0x14C) { failed_msg(s, i, "Could not install: this download is not a Windows program"); return; }
    spawn(s, i, f, f->name, f->parent);
}

/* -----------------------------------------------------------------------
 * The queue: what a program requires, first
 * ----------------------------------------------------------------------- */
static bool req_installed(const StoreApp *a) { return installed_exe(a) != NULL; }

/* 7-Zip's catalog entry when 7-Zip is missing (the Store unpacks archives
 * with it), else -1 */
static int sevenzip_needed(void)
{
    if (RamfsResolve(NULL, "\\Programs\\7-Zip\\7z.exe")) return -1;
    for (int i = 0; i < N_APPS; i++)
        if (sc_equal(g_catalog[i].name, "7-Zip")) return i;
    return -1;
}

static int q_app(const Store *s) { return s->qn ? s->q[s->qn - 1] : -1; }

/* The program's status line: which of what it needs is on its way */
static void queue_msg(Store *s)
{
    char m[72];
    ksnprintf(m, sizeof(m), "Getting %s first (%d of %d)...", g_catalog[s->q[s->qpos]].name, s->qpos + 1, s->qn - 1);
    set_msg(s, q_app(s), m);
}

static void queue_clear(Store *s) { s->qn = s->qpos = 0; s->q_wait = false; }

/* A step failed: the program's line says which, and the queue stops */
static void queue_fail(Store *s, int k)
{
    int app = q_app(s);
    char m[72];
    ksnprintf(m, sizeof(m), "Could not get %s, which it needs", g_catalog[k].name);
    queue_clear(s);
    failed_msg(s, app, m);
}

static void run_file(Store *s, int i, RamNode *f);
static void dl_start(Store *s, int i);

/* Start the queue's next step: fetch or install the next thing the program
 * needs, or once they are all there, the program's own step */
static void queue_step(Store *s)
{
    while (s->qpos < s->qn - 1) {
        int k = s->q[s->qpos];
        if (installed_exe(&g_catalog[k])) { s->qpos++; continue; }
        queue_msg(s);
        RamNode *f = downloaded_file(&g_catalog[k]);
        if (f) {
            run_file(s, k, f);
            if (s->unpack_i == k || s->setup[k]) { s->q_wait = true; return; }
            if (installed_exe(&g_catalog[k])) { s->qpos++; continue; }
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
    if (install) run_file(s, app, downloaded_file(&g_catalog[app]));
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
        if (!installed_exe(&g_catalog[k])) { queue_fail(s, k); return true; }
        s->qpos++;
    } else {                                            /* being fetched */
        if (s->dl == k) return false;
        if (!downloaded_file(&g_catalog[k]) || s->bad[k]) { queue_fail(s, k); return true; }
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
    if (!NetAvailable()) {
        for (int k = 0; k < n; k++)
            if (!downloaded_file(&g_catalog[need[k]])) { set_msg(s, i, "Failed: no network connection"); return true; }
    }
    memcpy(s->q, need, sizeof(int) * (size_t)n);
    s->q[n] = i;
    s->qn = n + 1;
    s->qpos = 0;
    s->q_install = install;
    s->q_wait = false;
    kprintf("[STORE] %s: needs %d more first\n", g_catalog[i].name, n);
    queue_step(s);
    return true;
}

/* Cancel the queue (and the download it has in flight) */
static void queue_cancel(Store *s)
{
    int app = q_app(s), k = s->q[s->qpos];
    if (s->dl == k) {
        if (s->op) NetRelease(s->op);
        s->op = NULL; s->phase = DL_NONE; s->dl = -1;
        set_msg(s, k, "");
    }
    queue_clear(s);
    set_msg(s, app, "");
    s->updating[app] = false;
}

/* The row's button: what it says and what it does */
typedef enum { BTN_GET, BTN_CANCEL, BTN_INSTALL, BTN_RUN, BTN_OPEN, BTN_UPDATE, BTN_NONE } BtnKind;

static bool app_installed(const StoreApp *a);
/* The catalog has a newer version of installed @a than the one recorded
 * (@have, when given, gets the recorded one).  Programs with no record
 * (installed before the Store kept them) or no catalog version have none,
 * as "winget upgrade" lists no Unknown versions */
static bool app_update(const StoreApp *a, char *have, int cap)
{
    char v[64];
    if (!a->version || !app_installed(a) || !installed_version(a, v, sizeof(v)) || !strcmp(v, "Unknown")) return false;
    if (store_version_cmp(a->version, v) <= 0) return false;
    if (have) ksnprintf(have, (size_t)cap, "%s", v);
    return true;
}
static int updates_count(void)
{
    int n = 0;
    for (int i = 0; i < N_APPS; i++) if (app_update(&g_catalog[i], NULL, 0)) n++;
    return n;
}

static bool is_runtime(const StoreApp *a) { return a->category == SC_RUNTIMES; }

static BtnKind row_button(const Store *s, int i)
{
    const StoreApp *a = &g_catalog[i];
    if (s->unpack_i == i || s->setup[i] || (s->remover && s->remove_i == i)) return BTN_NONE;
    if (s->dl == i || q_app(s) == i) return BTN_CANCEL;
    if (app_update(a, NULL, 0)) return BTN_UPDATE;
    if (installed_exe(a)) return is_runtime(a) ? BTN_NONE : BTN_OPEN;
    if (downloaded_file(a)) return a->kind == KIND_PORTABLE ? BTN_RUN : BTN_INSTALL;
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
    s->updating[i] = true;
    kprintf("[STORE] Updating %s to %s\n", g_catalog[i].name, g_catalog[i].version);   /* (not "NAME: ...", the outcome's form) */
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
    if (!can_remove(s, i)) return;
    RamNode *wg = RamfsResolve(NULL, "\\Windows\\System32\\winget.exe");
    if (!wg) { failed_msg(s, i, "Could not remove: winget.exe is missing"); return; }
    char id[130], cmd[200], err[160];
    store_app_id(&g_catalog[i], id, sizeof(id));
    ksnprintf(cmd, sizeof(cmd), "winget uninstall --id \"%s\" -e -h", id);
    UmProcess *p = UmSpawnElevated(wg, cmd, wg->parent, NULL, err, sizeof(err));
    if (!p) {
        char m[96];
        ksnprintf(m, sizeof(m), "Could not remove: %s", err);
        failed_msg(s, i, m);
        return;
    }
    kprintf("[STORE] Removing %s\n", g_catalog[i].name);
    s->remover = p;
    s->remove_i = i;
    set_msg(s, i, "Removing...");
}

/* winget ended: is the program gone? */
static bool remove_tick(Store *s)
{
    if (!s->remover) return false;
    UINT32 status = 0;
    char why[96] = "";
    if (!UmHasExited(s->remover, &status, why, sizeof(why))) return false;
    UmRelease(s->remover);
    s->remover = NULL;
    int i = s->remove_i;
    s->remove_i = -1;
    const StoreApp *a = &g_catalog[i];
    char m[96];
    if (!app_installed(a)) {
        char key[200];
        app_key(a, key, sizeof(key));
        um_registry_delete_tree(key);                /* (winget deleted it too) */
        set_msg(s, i, "Removed");
    } else if (why[0]) {
        ksnprintf(m, sizeof(m), "Could not remove: winget %s", why);
        failed_msg(s, i, m);
    } else {
        ksnprintf(m, sizeof(m), "Could not remove: winget stopped with code 0x%X", (unsigned)status);
        failed_msg(s, i, m);
    }
    return true;
}

static void press(Store *s, int i)
{
    if (s->catalog_op) { set_msg(s, i, "Wait for catalog refresh"); return; }
    const StoreApp *a = &g_catalog[i];
    switch (row_button(s, i)) {
    case BTN_GET:     if (!queue_start(s, i, false)) dl_start(s, i); break;
    case BTN_CANCEL:  if (s->qn) queue_cancel(s); else dl_cancel(s); break;
    case BTN_INSTALL: if (!queue_start(s, i, true)) run_file(s, i, downloaded_file(a)); break;
    case BTN_RUN: {
        RamNode *f = downloaded_file(a);
        UINT16 m = f ? pe_machine(f) : 0;
        if (m == 0x8664 || m == 0x14C) { AppRunProgram(f, f->name); set_msg(s, i, ""); }
        else if (f) failed_msg(s, i, "Could not run: this download is not a Windows program");
        break; }
    case BTN_UPDATE:  update_start(s, i); break;
    case BTN_OPEN: {                         /* console programs get a Terminal */
        RamNode *exe = installed_exe(a);
        if (exe) { AppRunProgram(exe, exe->name); set_msg(s, i, ""); }
        break; }
    case BTN_NONE:    break;
    }
}

/* -----------------------------------------------------------------------
 * What goes where
 * ----------------------------------------------------------------------- */
static bool app_installed(const StoreApp *a)
{
    return installed_exe(a) || (a->kind == KIND_PORTABLE && downloaded_file(a));
}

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
    case PG_HOME: case PG_UPDATES: return false;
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
    if (b->result != BADGE_PASSED) { ksnprintf(out, cap, "Failed last nightly"); *color = rating_color(4); }
    else { ksnprintf(out, cap, "%s", b->rating ? b->rating : "Verified"); *color = rating_color(rank); }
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
    char have[64];
    if (s->msg[i][0]) ksnprintf(line, cap, "%s", s->msg[i]);
    else if (app_update(a, have, sizeof(have))) ksnprintf(line, cap, "Update available: %s (you have %s)", a->version, have);
    else if (app_installed(a)) ksnprintf(line, cap, "Installed  -  %s", a->note);
    else if (a->size_mb) ksnprintf(line, cap, "%u MB  -  %s", a->size_mb, a->note);
    else ksnprintf(line, cap, "%s", a->note);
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
            if (app_update(&g_catalog[idx[j]], NULL, 0)) idx[k++] = idx[j];
            else rest[nr++] = idx[j];
        }
        memcpy(idx + k, rest, sizeof(int) * (size_t)nr);
    }
    if (!n) {
        const char *none = s->query[0] ? "Nothing in the App Store matches that."
                         : s->page == PG_MYAPPS ? "Nothing from the App Store is installed yet."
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
 * The Updates page: NovaOS itself (fs/update.c)
 * ----------------------------------------------------------------------- */
typedef enum { UB_NONE, UB_CHECK, UB_UPDATE, UB_RESTART } UpdBtn;

#define UPD_H 112

static UpdBtn upd_button(const UpdateStatus *u)
{
    if (u->busy) return UB_NONE;
    if (u->state == UPDATE_AVAILABLE) return UB_UPDATE;
    if (u->state == UPDATE_READY) return UB_RESTART;
    return UB_CHECK;
}

/* What the page says about the update, and whether that is a failure */
static bool upd_line(const UpdateStatus *u, char *line, int cap)
{
    char a[24], b[24];
    if (u->busy && u->state == UPDATE_DOWNLOADING) {
        AppFormatSize(u->got, a, sizeof(a));
        AppFormatSize(u->size, b, sizeof(b));
        ksnprintf(line, (size_t)cap, "%s  -  %s of %s", u->step, a, b);
    } else if (u->busy) {
        ksnprintf(line, (size_t)cap, "Checking for a newer NovaOS...");
    } else switch (u->state) {
    case UPDATE_CURRENT:   ksnprintf(line, (size_t)cap, "NovaOS %s is up to date.", NovaVersion()); break;
    case UPDATE_AVAILABLE:
        AppFormatSize(u->size, a, sizeof(a));
        ksnprintf(line, (size_t)cap, "NovaOS %s is available (%s)%s%s", u->version, a, u->notes[0] ? ": " : ".", u->notes);
        break;
    case UPDATE_READY:     ksnprintf(line, (size_t)cap, "NovaOS %s is ready: restart to finish the update.", u->version); break;
    case UPDATE_FAILED:    ksnprintf(line, (size_t)cap, "%s", u->error); return true;
    default:               ksnprintf(line, (size_t)cap, "Check whether a newer NovaOS is out."); break;
    }
    return false;
}

static int page_updates(Ui *u, GdiRect lr, int y)
{
    Store *s = u->s;
    if (u->paint) UpdateGetStatus(&s->upd);
    const UpdateStatus *st = &s->upd;
    GdiRect card = RECT(lr.x + 20, y + 6, lr.w - 40, UPD_H);
    GdiRect br = RECT(card.x + card.w - BTN_W - 14, card.y + (UPD_H - BTN_H) / 2, BTN_W, BTN_H);
    UpdBtn b = upd_button(st);
    if (b != UB_NONE) ui_hit(u, br, HIT_UPD, 0);
    if (!u->paint) return UPD_H + 80;
    GdiRoundRect(card, 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundGradV(RECT(card.x + 14, card.y + 14, TILE, TILE), TILE * 22 / 100,
                  GDI_C(0x3A, 0x8A, 0xF0), GDI_C(0x2A, 0xC8, 0xC8));
    GdiTextCenter(card.x + 14, card.y + 14 + (TILE - GDI_FONT_H) / 2, TILE, "N", GDI_WHITE);
    int tx = card.x + 14 + TILE + 16;
    char line[256];
    GdiTextBold(tx, card.y + 12, "NovaOS", UI_TEXT);
    ksnprintf(line, sizeof(line), "This PC has NovaOS %s", NovaVersion());
    GdiTextT(tx + GdiTextBoldW("NovaOS") + 10, card.y + 12, line, UI_TEXT3);
    ui_clip(u, RECT(lr.x, lr.y, card.x + card.w - BTN_W - 28 - lr.x, lr.h));
    bool bad = upd_line(st, line, sizeof(line));
    GdiTextT(tx, card.y + 36, line, bad ? GDI_C(0xFF, 0x8A, 0x80) : UI_TEXT2);
    GdiTextT(tx, card.y + 62, "An update replaces the system at the next restart; if the new", UI_TEXT3);
    GdiTextT(tx, card.y + 82, "version does not start, NovaOS goes back to this one.", UI_TEXT3);
    ui_unclip(u);
    static const char *labels[] = { "", "Check", "Update", "Restart" };
    if (ui_down(u, HIT_UPD, 0)) br.y += 1;
    if (b == UB_NONE) GdiTextCenter(br.x, br.y + (br.h - GDI_FONT_H) / 2, br.w,
                                    st->state == UPDATE_DOWNLOADING ? "Updating" : "Checking", UI_TEXT3);
    else UiButton(br, labels[b], b != UB_CHECK);
    int ty = card.y + UPD_H + 18;
    if (UpdateBootNotice()[0]) {
        GdiTextT(card.x + 4, ty, UpdateBootNotice(), UI_TEXT2);
        ty += 24;
    }
    char ch[512];
    UpdateGetChannel(ch, sizeof(ch));
    ksnprintf(line, sizeof(line), "Updates come from %s", ch);
    GdiTextT(card.x + 4, ty, line, UI_TEXT3);
    return UPD_H + 80;
}

/* The status changed in a way the page shows */
static bool upd_changed(const Store *s)
{
    UpdateStatus u;
    UpdateGetStatus(&u);
    return u.state != s->upd.state || u.busy != s->upd.busy || (u.got >> 20) != (s->upd.got >> 20) ||
           strcmp(u.step, s->upd.step);
}

static void upd_press(Store *s)
{
    switch (upd_button(&s->upd)) {
    case UB_CHECK:   UpdateCheck(); break;
    case UB_UPDATE:  UpdateInstall(); break;
    case UB_RESTART: DesktopRestart(); break;
    case UB_NONE:    break;
    }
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
        if (a->size_mb) ksnprintf(line, sizeof(line), "%s  -  %s  -  %u MB", a->publisher, g_cat_label[a->category], a->size_mb);
        else ksnprintf(line, sizeof(line), "%s  -  %s", a->publisher, g_cat_label[a->category]);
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
            ksnprintf(line, sizeof(line), "%d experimental app%s start%s on NovaOS, but a big part doesn't work yet.  "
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
    if (a->size_mb) { ksnprintf(line, sizeof(line), "%u MB", a->size_mb); fx += detail_fact(u, fx, y, "Download", line); }
    if (a->version) fx += detail_fact(u, fx, y, "Version", a->version);
    char have[64];
    if (app_installed(a) && installed_version(a, have, sizeof(have)) && (!a->version || strcmp(have, a->version)))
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
            n += ksnprintf(line + n, sizeof(line) - (size_t)n, "%s%s", q ? ", " : "", g_catalog[a->req[q]].name);
        fx += detail_fact(u, fx, y, "Get also installs", line);
    }
    fx += detail_fact(u, fx, y, "On this PC", installed_exe(a) ? "Installed" : downloaded_file(a) ? "Downloaded" : "Not installed");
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
        if (a->id) ksnprintf(line, sizeof(line), "winget install %s", a->id);
        else ksnprintf(line, sizeof(line), "store install %s", a->name);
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
    if (s->detail >= 0) ksnprintf(out, cap, "%s", g_catalog[s->detail].name);
    else if (s->query[0]) ksnprintf(out, cap, "Results for \"%s\"", s->query);
    else ksnprintf(out, cap, "%s", s->page == PG_HOME ? "" : g_page_name[s->page]);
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

/* The page at @lr (screen), scrolled; returns its whole height */
static int page_content(Ui *u, GdiRect lr)
{
    Store *s = u->s;
    int y = lr.y - s->bar.pos;
    u->clip = lr;
    ui_unclip(u);
    if (s->detail >= 0) return page_detail(u, lr, y);
    if (s->query[0]) return page_rows(u, lr, y);
    if (s->page == PG_HOME) return page_home(u, lr, y);
    if (s->page == PG_UPDATES) return page_updates(u, lr, y);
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
        ksnprintf(hint, sizeof(hint), "Search %d apps", N_APPS);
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
        int nu = i == PG_MYAPPS ? updates_count() : 0;    /* My apps: how many have an update */
        if (nu) {
            char cnt[8];
            ksnprintf(cnt, sizeof(cnt), "%d", nu);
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
        ksnprintf(when, sizeof(when), "Ratings are from the nightly app tests of %s.", g_store_badges->date);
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
    if (s->page != PG_UPDATES || s->query[0]) {
        static int idx[STORE_MAX_APPS];   /* (static: off the stack) */
        int n = visible(s, idx);
        char cnt[32];
        int nu = s->page == PG_MYAPPS && !s->query[0] ? updates_count() : 0;
        if (nu) ksnprintf(cnt, sizeof(cnt), "%d app%s, %d update%s", n, n == 1 ? "" : "s", nu, nu == 1 ? "" : "s");
        else ksnprintf(cnt, sizeof(cnt), "%d app%s", n, n == 1 ? "" : "s");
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
    if (s->dl >= 0 && s->phase == DL_FETCH && s->op && a->size_mb) {
        int bw = 140, got = (int)(s->op->len >> 10), all = (int)a->size_mb << 10;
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
        if (more > 0) ksnprintf(line, sizeof(line), "%s, which it needs: %s; %d more queued", a->name, what, more);
        else ksnprintf(line, sizeof(line), "%s, which it needs: %s", a->name, what);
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
static void log_view(Store *s, GdiRect c)
{
    if (s->bar.held != UI_SB_NONE) return;
    GdiRect lr = r_list(s, c);
    int maxpos = s->bar.max > s->bar.page ? s->bar.max - s->bar.page : 0;
    char title[96];
    page_title(s, title, sizeof(title));
    int key = s->detail >= 0 ? 1000 + s->detail : s->page;
    for (const char *q = s->query; *q; q++) key = key * 31 + *q;
    int now[8] = { key, s->bar.pos, maxpos, s->bar.page, c.x + lr.x, c.y + lr.y, lr.w, lr.h };
    if (!memcmp(now, s->logged, sizeof(now))) return;
    memcpy(s->logged, now, sizeof(now));
    kprintf("[STORE] view: %s: scrolled %d of %d px, page %d; bar:%s; list %d,%d %dx%d\n", title[0] ? title : "Home",
            s->bar.pos, maxpos, s->bar.page, UiScrollNeeded(&s->bar) ? " vertical" : "",
            c.x + lr.x, c.y + lr.y, lr.w, lr.h);
}

static void store_paint(WND *w)
{
    Store *s = w->user;
    GdiRect c = WmClientRect(w);
    set_bar(s, c);
    store_layout(s, c, true, -1, -1, NULL);
    UiScrollDraw(&s->bar, r_bar(s, c), c);
    log_view(s, c);
}

/* -----------------------------------------------------------------------
 * Input
 * ----------------------------------------------------------------------- */
static void go_page(Store *s, int page)
{
    s->page = page; s->detail = -1; s->query[0] = 0;
    UiScrollTo(&s->bar, 0);
    UpdateGetStatus(&s->upd);
    if (page == PG_UPDATES && s->upd.state == UPDATE_IDLE && !s->upd.busy) UpdateCheck();   /* (the first look checks) */
}
static void go_detail(Store *s, int i)
{
    s->back_pos = s->bar.pos;
    s->detail = i;
    s->media_want = true;                   /* (its screenshot comes first) */
    UiScrollTo(&s->bar, 0);
    kprintf("[STORE] page: %s\n", g_catalog[i].name);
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
        case HIT_UPD:     upd_press(s); break;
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
    if (s->op) NetRelease(s->op);
    if (s->catalog_op) NetRelease(s->catalog_op);
    if (s->media_op) NetRelease(s->media_op);
    pics_forget();
    if (s->unpack) UmDetach(s->unpack);          /* let 7-Zip finish on its own */
    for (int i = 0; i < STORE_MAX_APPS; i++)     /* and the installers */
        if (s->setup[i]) UmDetach(s->setup[i]);
    if (s->remover) UmDetach(s->remover);        /* and winget removing a program */
    kfree(s);
    w->user = NULL;
    if (g_store == w) g_store = NULL;
}

/* "store install NAME" in the Terminal: press the row's button as a click
 * would (Get, or Install once the file is in C:\Downloads).  The Store
 * window opens in the background; the outcome lands in the serial log as
 * "[STORE] NAME: Installed ..." or "... Failed/Could not ...". */
const char *StoreInstall(const char *name)
{
    WND *was = WmActiveWindow();
    StoreOpen();
    if (!g_store) return "Could not open the App Store.";
    if (was && was != g_store) WmSetActive(was);
    Store *s = g_store->user;
    if (s->catalog_op) return "Wait for catalog refresh.";
    int i = 0;
    for (; i < N_APPS; i++) {
        const char *a = g_catalog[i].name, *b = name;
        while (*a && (*a | 0x20) == (*b | 0x20)) { a++; b++; }
        if (!*a && !*b) break;
    }
    if (i == N_APPS) return "There is no such program in the App Store.";
    if (installed_exe(&g_catalog[i])) {
        kprintf("[STORE] %s: Installed already\n", g_catalog[i].name);
        return "Installed already.";
    }
    press(s, i);
    return s->msg[i][0] ? s->msg[i] : "Started.";
}

/* The Store opened in the background (the Terminal keeps the keyboard)
 * and the catalog index of program @name, or -1 with *why set */
static int store_find(const char *name, const char **why)
{
    WND *was = WmActiveWindow();
    StoreOpen();
    if (!g_store) { *why = "Could not open the App Store."; return -1; }
    if (was && was != g_store) WmSetActive(was);
    if (((Store *)g_store->user)->catalog_op) { *why = "Wait for catalog refresh."; return -1; }
    for (int i = 0; i < N_APPS; i++)
        if (sc_equal(g_catalog[i].name, name)) return i;
    *why = "There is no such program in the App Store.";
    return -1;
}

/* "store update NAME" in the Terminal: My apps' Update; "store update"
 * alone lists what has one.  The outcome lands in the serial log as
 * "[STORE] NAME: Installed ..." */
const char *StoreUpdate(const char *name)
{
    static char out[200];
    const char *why;
    if (!name[0]) {
        if (store_find("", &why) < 0 && !g_store) return why;     /* (opens it: the catalog loads) */
        int n = 0;
        n += ksnprintf(out, sizeof(out), "Updates:");
        int count = 0;
        for (int i = 0; i < N_APPS && n < (int)sizeof(out) - 1; i++) {
            char have[64];
            if (!app_update(&g_catalog[i], have, sizeof(have))) continue;
            n += ksnprintf(out + n, sizeof(out) - (size_t)n, "%s %s %s -> %s", count++ ? "," : "", g_catalog[i].name, have, g_catalog[i].version);
        }
        return count ? out : "No updates.";
    }
    int i = store_find(name, &why);
    if (i < 0) return why;
    Store *s = g_store->user;
    if (!app_update(&g_catalog[i], NULL, 0)) {
        kprintf("[STORE] %s: No update\n", g_catalog[i].name);
        return "No update.";
    }
    update_start(s, i);
    return s->msg[i][0] ? s->msg[i] : "Started.";
}

/* "store remove NAME" in the Terminal: the app page's Remove; the outcome
 * lands in the serial log as "[STORE] NAME: Removed" or "... Could not ..." */
const char *StoreRemove(const char *name)
{
    const char *why;
    int i = store_find(name, &why);
    if (i < 0) return why;
    Store *s = g_store->user;
    if (!app_installed(&g_catalog[i])) return "It is not installed.";
    if (!can_remove(s, i)) return g_catalog[i].system ? "It is in the system folders: the Store does not remove it." : "Busy: try again in a moment.";
    remove_start(s, i);
    return s->msg[i][0] ? s->msg[i] : "Started.";
}

/* "store close" in the Terminal: close the App Store's window (one
 * "store install" opened in the background), as its close button would */
const char *StoreClose(void)
{
    if (!g_store) return "The App Store is not open.";
    WmRequestClose(g_store);
    return "Closed the App Store.";
}

/* "store refresh" in the Terminal: the Store opens in the background, as
 * for "store install", so the Terminal keeps the keyboard */
const char *StoreRefresh(void)
{
    WND *was = WmActiveWindow();
    StoreOpen();
    if (!g_store) return "Could not open the App Store.";
    if (was && was != g_store) WmSetActive(was);
    Store *s = g_store->user;
    catalog_refresh(s);
    return s->catalog_msg;
}

void StoreShowUpdates(void)
{
    StoreOpen();
    if (!g_store) return;
    Store *s = g_store->user;
    s->page = PG_UPDATES; s->detail = -1; s->query[0] = 0;
    UiScrollTo(&s->bar, 0);
    UpdateGetStatus(&s->upd);
    if (s->upd.state == UPDATE_IDLE && !s->upd.busy) UpdateCheck();
}

void StoreOpen(void)
{
    if (g_store) {
        Store *s = g_store->user;
        memset(s->logged, 0xFF, sizeof(s->logged));   /* log the view again */
        WmSetActive(g_store);
        return;
    }
    Store *s = kzalloc(sizeof(Store));
    if (!s) return;
    s->dl = -1;
    s->detail = -1;
    s->unpack_i = -1;
    s->remove_i = -1;
    catalog_load(s);
    s->media_want = true;                   /* fetch the pictures this PC lacks */
    WND *w = AppCreateWindow(APP_STORE, "App Store", 980, 640, UI_BG);
    if (!w) { kfree(s); return; }
    w->user     = s;
    w->on_paint = store_paint;
    w->on_mouse = store_mouse;
    w->on_key   = store_key;
    w->on_close = store_close;
    w->on_tick  = store_tick;
    w->rbutton  = true;                     /* the wheel scrolls the list */
    g_store = w;
}
