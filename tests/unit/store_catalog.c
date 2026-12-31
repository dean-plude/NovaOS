/* Host regression harness: executes the production parser and refresh state
 * machine. Only networking, persistence and the UI scroll operation are mocked. */
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#undef __always_inline
#include "../../kernel/apps/store.c"

void *kzalloc(size_t n) { return calloc(1, n); }
void kfree(void *p) { free(p); }
void kprintf(const char *fmt, ...) { (void)fmt; }
void UmDetach(UmProcess *p) { (void)p; }
void UiScrollTo(UiScroll *s, int p) { s->pos = p; }
void IconFree(GdiIcon *ic) { (void)ic; }
/* (the queue's path: nothing is downloaded or installed here) */
#include <stdarg.h>
int ksnprintf(char *buf, size_t n, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); int r = vsnprintf(buf, n, fmt, ap); va_end(ap); return r;
}
RamNode *RamfsRoot(void) { return NULL; }
RamNode *RamfsFind(RamNode *d, const char *name) { (void)d; (void)name; return NULL; }
void RamfsPath(const RamNode *node, char *buf, int cap) { (void)node; if (cap) buf[0] = 0; }
UmProcess *UmSpawnElevated(RamNode *exe, const char *cmdline, RamNode *cwd, UmConsole *con, char *err, int cap)
{ (void)exe; (void)cmdline; (void)cwd; (void)con; snprintf(err, (size_t)cap, "no programs here"); return NULL; }
bool AppRunMsi(RamNode *msi) { (void)msi; return false; }
void AppRunProgram(RamNode *exe, const char *cmdline) { (void)exe; (void)cmdline; }
static RamNode windows, dir, offline, saved, temporary, channel, badges, nightly2;
/* "updates": a portable program counts as installed while its download is
 * there; the registry is a few values in memory */
static RamNode download;
static bool downloads_present;
static struct { char key[200], name[40], val[80]; } reg[32];
static int nreg;
bool um_registry_get_sz(const char *path, const char *name, char *out, int cap)
{
    for (int i = 0; i < nreg; i++)
        if (!strcmp(reg[i].key, path) && !strcmp(reg[i].name, name)) { snprintf(out, (size_t)cap, "%s", reg[i].val); return true; }
    return false;
}
void um_registry_set_sz(const char *path, const char *name, const char *val)
{
    int i = 0;
    while (i < nreg && (strcmp(reg[i].key, path) || strcmp(reg[i].name, name))) i++;
    if (i == nreg) { assert(nreg < 32); nreg++; }
    snprintf(reg[i].key, sizeof(reg[i].key), "%s", path);
    snprintf(reg[i].name, sizeof(reg[i].name), "%s", name);
    snprintf(reg[i].val, sizeof(reg[i].val), "%s", val);
}
bool um_registry_delete_tree(const char *path)
{
    int k = 0;
    for (int i = 0; i < nreg; i++) if (strcmp(reg[i].key, path)) reg[k++] = reg[i];
    nreg = k;
    return true;
}
static bool have_badges, have_cache, write_ok = true, rename_ok = true, available = true, have_channel, have_nightly;
static NetOp operation;
static int releases, requests, response_status = 200;
static const char *response, *redirect = "";
static UINT32 response_len;
RamNode *RamfsResolve(RamNode *cwd, const char *path)
{
    (void)cwd;
    if (!strcmp(path, "\\Windows")) return &windows;
    if (!strcmp(path, STORE_DEFAULT_PATH)) return &offline;
    if (!strcmp(path, STORE_CATALOG_PATH)) return have_cache ? &saved : NULL;
    if (!strcmp(path, STORE_CATALOG2_PATH)) return have_nightly ? &nightly2 : NULL;
    if (!strcmp(path, STORE_CHANNEL_PATH)) return have_channel ? &channel : NULL;
    if (!strcmp(path, STORE_BADGES_PATH)) return have_badges ? &badges : NULL;
    if (downloads_present && !strncmp(path, "\\Downloads\\", 11)) return &download;
    return NULL;
}
bool RamfsLoad(RamNode *f) { return f->data != NULL; }
RamNode *RamfsCreate(RamNode *parent, const char *name, bool isdir)
{
    (void)parent; (void)isdir;
    return !strcmp(name, "AppStore") ? &dir : &temporary;
}
bool RamfsWrite(RamNode *f, const char *data, UINT32 len)
{
    if (!write_ok) return false;
    free(f->data); f->data = malloc(len); assert(f->data); memcpy(f->data, data, len); f->size = len;
    return true;
}
bool RamfsRename(RamNode *n, RamNode *parent, const char *name, bool replace)
{
    (void)parent; (void)replace;
    if (!rename_ok) return false;
    if (!strcmp(name, "badges.json")) {
        free(badges.data); badges.data = n->data; badges.size = n->size;
        n->data = NULL; n->size = 0; have_badges = true; return true;
    }
    if (!strcmp(name, "catalog-2.json")) {
        free(nightly2.data); nightly2.data = n->data; nightly2.size = n->size;
        n->data = NULL; n->size = 0; have_nightly = true; return true;
    }
    assert(!strcmp(name, "catalog.json"));
    free(saved.data); saved.data = n->data; saved.size = n->size;
    n->data = NULL; n->size = 0; have_cache = true; return true;
}
bool RamfsDelete(RamNode *n) { if (n == &nightly2) have_nightly = false; free(n->data); n->data = NULL; n->size = 0; return true; }
bool NetAvailable(void) { return available; }
NetOp *NetResolve(const char *h) { (void)h; requests++; memset(&operation, 0, sizeof(operation)); return &operation; }
NetOp *NetHttpGetAddr(const NetIp *ip, UINT16 port, const char *host, const char *path, bool tls)
{
    (void)ip; (void)port; (void)host; (void)path; assert(tls);
    requests++; memset(&operation, 0, sizeof(operation)); return &operation;
}
void NetRelease(NetOp *op) { assert(op == &operation); releases++; }
/* Use the real URL parser from kernel/net/url.c (linked by the Python runner). */
int NetHttpParse(const NetOp *op, const char **body, UINT32 *len, char *loc, int cap)
{
    (void)op; *body = response; *len = response_len;
    snprintf(loc, (size_t)cap, "%s", redirect); return response_status;
}
static char *read_file(const char *path, UINT32 *len)
{
    FILE *f = fopen(path, "rb"); assert(f); fseek(f, 0, SEEK_END); long n = ftell(f);
    assert(n >= 0); rewind(f); char *p = malloc((size_t)n + 1); assert(p);
    assert(fread(p, 1, (size_t)n, f) == (size_t)n); fclose(f); p[n] = 0; *len = (UINT32)n; return p;
}
static void complete(Store *s, const char *body, UINT32 len)
{
    catalog_refresh(s); assert(s->catalog_op);
    operation.state = NET_DONE; assert(catalog_tick(s)); assert(s->catalog_phase == DL_FETCH);
    response = body; response_len = len; operation.state = NET_DONE;
    assert(catalog_tick(s));
    if (s->catalog_op) {        /* the catalog was taken: the badges fetch fails, keeping the old ones */
        assert(s->catalog_stage == CAT_BADGES && s->catalog_phase == DL_RESOLVE);
        operation.state = NET_FAILED; assert(catalog_tick(s));
    }
    assert(!s->catalog_op);
}
/* A refresh whose catalog and badges downloads both succeed */
static void complete_badges(Store *s, const char *catalog, UINT32 clen, const char *body)
{
    catalog_refresh(s); operation.state = NET_DONE; assert(catalog_tick(s));
    response = catalog; response_len = clen; operation.state = NET_DONE; assert(catalog_tick(s));
    assert(s->catalog_stage == CAT_BADGES && s->catalog_op && !strcmp(s->catalog_host, "raw.githubusercontent.com"));
    operation.state = NET_DONE; assert(catalog_tick(s)); assert(s->catalog_phase == DL_FETCH);
    response = body; response_len = (UINT32)strlen(body); operation.state = NET_DONE;
    assert(catalog_tick(s)); assert(!s->catalog_op);
}
static bool nothing_installed(const StoreApp *a) { (void)a; return false; }
int main(int argc, char **argv)
{
    assert(argc >= 2); UINT32 len; char *body = read_file(argv[1], &len);
    if (argc == 3 && !strcmp(argv[2], "badges")) {
        StoreBadges *b = store_badges_parse(body, len);
        if (!b) { free(body); return 1; }
        printf("%d %s %s\n", b->count, b->date, b->commit);
        for (int i = 0; i < b->count; i++)
        {
            const StoreBadge *e = &b->badges[i];
            printf("%s|%d|%s", e->name, e->result, e->rating ? e->rating : "");
            if (e->icon || e->shot) printf("|%s|%s", e->icon ? e->icon : "", e->shot ? e->shot : "");
            printf("\n");
        }
        kfree(b); free(body); return 0;
    }
    if (argc == 3 && !strcmp(argv[2], "versions")) {      /* each line "A B": the sign of A against B */
        char a[64], b[64];
        int used;
        for (const char *p = body; sscanf(p, "%63s %63s%n", a, b, &used) == 2; p += used) {
            int r = store_version_cmp(a, b);
            printf("%d\n", (r > 0) - (r < 0));
        }
        free(body); return 0;
    }
    StoreCatalog *c = store_catalog_parse(body, len);
    if (argc == 3 && !strcmp(argv[2], "updates")) {       /* My apps: the record, Update and its line; the Updates page */
        assert(c); g_store_catalog = c; downloads_present = true;
        Store s = {0}; s.dl = s.unpack_i = s.detail = s.remove_i = -1;
        char key[200], line[96];
        for (int i = 0; i < c->count; i++) {
            const StoreApp *a = &c->apps[i];
            printf("%s: before=%d", a->name, app_update(a, NULL, 0));      /* no record: no update */
            set_msg(&s, i, "Installed");                                    /* the Store installed it */
            app_key(a, key, sizeof(key));
            char v[64] = "";
            um_registry_get_sz(key, "Version", v, sizeof(v));
            printf(" key=%s version=%s source=", key + strlen("Machine\\" STORE_PACKAGES_KEY "\\"), v);
            um_registry_get_sz(key, "Source", v, sizeof(v)); printf("%s", v);
            printf(" installed=%d", app_update(a, NULL, 0));
            um_registry_set_sz(key, "Version", "0.1");                    /* an older one installed */
            s.msg[i][0] = 0;
            status_line(&s, i, line, sizeof(line));
            printf(" old=%d button=%d line=%s", app_update(a, NULL, 0), row_button(&s, i), line);
            printf(" updates=%d", updates_count());
            s.page = PG_UPDATES; printf(" listed=%d", on_page(&s, a));   /* the Updates page lists it */
            s.page = PG_HOME;
            um_registry_delete_tree(key);
            printf(" removed=%d\n", installed_version(a, v, sizeof(v)));
        }
        kfree(c); free(body); return 0;
    }
    if (argc == 3 && !strcmp(argv[2], "requires")) {     /* each program's install order, nothing installed */
        if (!c) { free(body); return 1; }
        int sevenzip = -1;
        for (int i = 0; i < c->count; i++) if (!strcmp(c->apps[i].name, "7-Zip")) sevenzip = i;
        for (int i = 0; i < c->count; i++) {
            int need[STORE_QUEUE_MAX], n = store_requirements(c, i, nothing_installed, sevenzip, need, STORE_QUEUE_MAX);
            printf("%s:", c->apps[i].name);
            for (int k = 0; k < n; k++) printf("%s%s", k ? "," : " ", c->apps[need[k]].name);
            printf("\n");
        }
        kfree(c); free(body); return 0;
    }
    if (argc == 2) {
        if (!c) { free(body); return 1; }
        printf("%d\n", c->count);
        for (int i = 0; i < c->count; i++) printf("%s\n", c->apps[i].name);
        kfree(c); free(body); return 0;
    }
    assert(c); int original_count = c->count; char original_first[81] = "";
    if (original_count) strcpy(original_first, c->apps[0].name);
    kfree(c); offline.data = body; offline.size = len;
    Store s = {0}; s.dl = s.unpack_i = s.detail = -1;
    assert(catalog_load(&s)); assert(N_APPS == original_count);
    if (original_count) assert(!strcmp(g_catalog[0].name, original_first));
    StoreCatalog *old = g_store_catalog;
    available = false; catalog_refresh(&s); assert(!s.catalog_op && g_store_catalog == old); available = true;
    s.dl = 0; catalog_refresh(&s); assert(!s.catalog_op); s.dl = -1;
    s.unpack = (UmProcess *)&s; catalog_refresh(&s); assert(!s.catalog_op); s.unpack = NULL;
    have_channel = true; channel.data = "http://example.org/list.json"; channel.size = (UINT32)strlen(channel.data);
    catalog_refresh(&s); assert(!s.catalog_op);
    /* the list from a channel of one's own (no nightly catalog first) */
    channel.data = "https://example.org/catalog.json\r\n"; channel.size = (UINT32)strlen(channel.data);
    catalog_refresh(&s); operation.state = NET_FAILED; assert(catalog_tick(&s)); assert(g_store_catalog == old);
    complete(&s, "{}", 2); assert(g_store_catalog == old && !have_cache);
    write_ok = false; complete(&s, body, len); assert(g_store_catalog == old && !have_cache); write_ok = true;
    rename_ok = false; complete(&s, body, len); assert(g_store_catalog == old && !have_cache); rename_ok = true;
    catalog_refresh(&s); operation.state = NET_DONE; catalog_tick(&s);
    response_status = 302; redirect = "http://example.org/catalog.json"; operation.state = NET_DONE;
    assert(catalog_tick(&s)); assert(!s.catalog_op && g_store_catalog == old);
    response_status = 200; redirect = "";
    complete(&s, body, len); assert(g_store_catalog != old && have_cache);
    assert(saved.size == len && !memcmp(saved.data, body, len));
    if (original_count) assert(!strcmp(g_catalog[0].name, original_first));
    old = g_store_catalog;
    complete(&s, "{\"schema_version\":1,\"apps\":[]}", 30);
    assert(g_store_catalog != old && N_APPS == 0); /* independent list replacement */
    assert(catalog_load(&s)); assert(N_APPS == 0); /* saved copy survives reopening */
    old = g_store_catalog;
    complete(&s, "broken", 6); assert(g_store_catalog == old && N_APPS == 0);
    saved.data[0] = '!'; assert(catalog_load(&s)); assert(N_APPS == original_count); /* damaged cache -> offline fallback */
    catalog_refresh(&s); operation.state = NET_DONE; catalog_tick(&s);
    operation.len = STORE_JSON_MAX + 65537; assert(catalog_tick(&s)); assert(!s.catalog_op);
    response_status = 302; redirect = "/moved-catalog.json";
    catalog_refresh(&s); operation.state = NET_DONE; catalog_tick(&s);
    operation.state = NET_DONE; assert(catalog_tick(&s)); assert(s.catalog_op && s.catalog_phase == DL_RESOLVE);
    assert(!strcmp(s.catalog_path, redirect));
    operation.state = NET_DONE; catalog_tick(&s);
    response_status = 200; redirect = ""; response = body; response_len = len;
    operation.state = NET_DONE; assert(catalog_tick(&s)); assert(s.catalog_stage == CAT_BADGES && s.catalog_op);
    operation.state = NET_FAILED; assert(catalog_tick(&s)); assert(!s.catalog_op);
    /* badges: fetched after the catalog, kept when that fetch fails, read back offline */
    const char *nightly = "{\"schema_version\":1,\"date\":\"2026-10-14\",\"commit\":\"549c6c7\","
                          "\"apps\":[{\"name\":\"7-zip\",\"result\":\"passed\",\"rating\":\"Gold\"}]}";
    complete_badges(&s, body, len, nightly);
    assert(have_badges && g_store_badges && g_store_badges->count == 1);
    assert(store_badge(g_store_badges, "7-Zip") && !store_badge(g_store_badges, "Krita"));
    StoreBadges *kept = g_store_badges;
    complete_badges(&s, body, len, "{\"schema_version\":1,\"apps\":[]}");   /* invalid: no date */
    assert(g_store_badges == kept && !strcmp(s.catalog_msg, "Catalog updated; badges kept"));
    kfree(g_store_badges); g_store_badges = NULL;
    assert(catalog_load(&s)); assert(g_store_badges && g_store_badges->count == 1);
    kfree(g_store_badges); g_store_badges = NULL; free(badges.data); badges.data = NULL; have_badges = false;
    have_channel = false;
    /* the default channel: the nightly run's schema 2 catalog first, with
     * its own badges; a schema 1 answer there, or none, falls back to the
     * list (then the badges), which takes the nightly copy off the disk */
    if (argc == 4) {
        UINT32 nlen; char *nbody = read_file(argv[3], &nlen);
        catalog_refresh(&s); assert(s.catalog_stage == CAT_NIGHTLY && !strcmp(s.catalog_path, "/dean-plude/NovaOS/store-badges/catalog-2.json"));
        operation.state = NET_DONE; assert(catalog_tick(&s));
        response = nbody; response_len = nlen; operation.state = NET_DONE; assert(catalog_tick(&s));
        assert(!s.catalog_op && have_nightly && g_store_catalog->schema == 2 && g_store_badges && g_badges_own);
        assert(!strncmp(s.catalog_msg, "Catalog and badges updated (nightly tests of ", 45));
        const StoreBadge *kb = store_badge(g_store_badges, "OpenTyrian");
        assert(kb && kb->result == BADGE_PASSED && !strcmp(kb->rating, "Gold") && kb->icon && kb->shot);
        int t = 0;
        while (t < N_APPS && strcmp(g_catalog[t].name, "OpenTyrian")) t++;
        assert(t < N_APPS && g_catalog[t].category == SC_GAMES && g_catalog[t].works && on_shelf(&g_catalog[t]));
        for (int i = 0; i < N_APPS; i++) if (g_catalog[i].hidden) assert(!on_shelf(&g_catalog[i]));
        StoreCatalog *two = g_store_catalog;
        assert(catalog_load(&s) && g_store_catalog != two && g_store_catalog->schema == 2);   /* read back first */
        assert(!strcmp(s.catalog_msg, "Using nightly catalog") && g_badges_own);
        /* a schema 1 file at the nightly address is refused: the list follows, then the badges */
        catalog_refresh(&s); operation.state = NET_DONE; assert(catalog_tick(&s));
        response = body; response_len = len; operation.state = NET_DONE; assert(catalog_tick(&s));
        assert(s.catalog_stage == CAT_LIST && s.catalog_op && !strcmp(s.catalog_path, "/dean-plude/NovaOS/main/userland/store/catalog.json"));
        assert(g_store_catalog->schema == 2 && have_nightly);
        operation.state = NET_DONE; assert(catalog_tick(&s));
        operation.state = NET_DONE; assert(catalog_tick(&s));
        assert(s.catalog_stage == CAT_BADGES && g_store_catalog->schema == 1 && !have_nightly && !g_badges_own);
        operation.state = NET_FAILED; assert(catalog_tick(&s)); assert(!s.catalog_op);
        /* no nightly catalog at all (a failed lookup): the same */
        catalog_refresh(&s); operation.state = NET_FAILED; assert(catalog_tick(&s));
        assert(s.catalog_stage == CAT_LIST && s.catalog_op);
        operation.state = NET_FAILED; assert(catalog_tick(&s));
        assert(!s.catalog_op && !strcmp(s.catalog_msg, "Refresh failed; keeping catalog"));
        free(nbody); free(nightly2.data); nightly2.data = NULL;
    }
    /* Get on a program that requires others: they are queued first (7-Zip
     * ahead, as nothing here has it), the first one's download starts, and
     * Cancel ends the queue; a refresh waits for a queue */
    int tyrian = 0;
    while (tyrian < N_APPS && strcmp(g_catalog[tyrian].name, "OpenTyrian")) tyrian++;
    assert(tyrian < N_APPS && g_catalog[tyrian].nreq == 2);
    assert(queue_start(&s, tyrian, false));
    assert(s.qn == 4 && q_app(&s) == tyrian && s.dl == s.q[0] && !strcmp(g_catalog[s.q[0]].name, "7-Zip"));
    assert(!strcmp(g_catalog[s.q[1]].name, "Mesa 3D") && !strcmp(g_catalog[s.q[2]].name, "DXVK"));
    assert(!strncmp(s.msg[tyrian], "Getting 7-Zip first (1 of 3)...", 31));
    assert(row_button(&s, tyrian) == BTN_CANCEL);
    catalog_refresh(&s); assert(!s.catalog_op);
    press(&s, tyrian); assert(!s.qn && s.dl < 0 && !s.msg[tyrian][0]);
    Store *closing = kzalloc(sizeof(*closing)); closing->dl = closing->unpack_i = -1;
    catalog_refresh(closing); assert(closing->catalog_op);
    WND window = {0}; window.user = closing; g_store = &window;
    int before_close = releases; store_close(&window);
    assert(releases == before_close + 1 && !g_store && !window.user);
    assert(releases > 0 && requests > 0);
    kfree(g_store_catalog); g_store_catalog = NULL; free(saved.data); free(body);
    puts("refresh and offline fallback checks passed"); return 0;
}
