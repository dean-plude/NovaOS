/* Host regression harness: executes the production parser and the App
 * Store's own logic (userland/programs/novastore.c: refresh, updates, the
 * queue).  Only what it asks of Windows (novastore/sys.h, appstore/
 * install.h) and of novaui.dll is mocked. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <assert.h>
#undef __always_inline
#define main novastore_main
#include "../../userland/programs/novastore.c"
#undef main

/* -- novaui -- */
void UiLog(const char *fmt, ...) { (void)fmt; }
UINT64 UiTicks(void) { return 0; }
void UiScrollTo(UiScroll *s, int p) { s->pos = p; }
void IconFree(GdiIcon *ic) { (void)ic; }
bool UiOpen(const char *path) { (void)path; return false; }
int UiFileRead(const char *path, void *buf, UINT32 cap, UINT64 *size) { (void)path; (void)buf; (void)cap; (void)size; return -1; }
void AppFormatSize(UINT64 bytes, char *buf, int cap) { snprintf(buf, (size_t)cap, "%llu", (unsigned long long)bytes); }

/* -- install.h: a portable program counts as installed while its download
 * is there; the records are kept in memory -- */
static bool downloads_present;
static Record records[32];
static int nrecords;
bool exists(const char *path) { return downloads_present && !strncmp(path, "C:\\Downloads\\", 13); }
bool is_dir(const char *path) { (void)path; return false; }
void make_dirs(const char *path) { (void)path; }
bool delete_tree(const char *path) { (void)path; return true; }
bool ends_with(const char *s, const char *ext) { size_t n = strlen(s), e = strlen(ext); return n >= e && !strcmp(s + n - e, ext); }
bool store_program(const StoreApp *a, char *exe) { (void)a; (void)exe; return false; }
bool record_read(const char *id, Record *r)
{
    for (int i = 0; i < nrecords; i++) if (!strcmp(records[i].id, id)) { *r = records[i]; return true; }
    return false;
}
void record_delete(const char *id)
{
    int k = 0;
    for (int i = 0; i < nrecords; i++) if (strcmp(records[i].id, id)) records[k++] = records[i];
    nrecords = k;
}
bool record_write(const Record *r)
{
    record_delete(r->id);
    assert(nrecords < 32); records[nrecords++] = *r;
    return true;
}
void store_record(const StoreApp *a, Record *r)     /* (install.c's, without what the tests do not look at) */
{
    memset(r, 0, sizeof(*r));
    store_app_id(a, r->id, sizeof(r->id));
    snprintf(r->version, sizeof(r->version), "%s", a->version ? a->version : "Unknown");
    snprintf(r->source, sizeof(r->source), "novaos");
}
void store_unpack_command(const StoreApp *a, const char *file, char *cmd, int cap, char *tar)
{ (void)a; (void)file; (void)cap; cmd[0] = tar[0] = 0; }
void move_system_files(const StoreApp *a) { (void)a; }
bool share_folder(const char *dir) { (void)dir; return true; }
int system_path(const StoreApp *a, bool add) { (void)a; (void)add; return 0; }

/* -- sys.h: the App Store's folder is a few files in memory, a fetch is
 * what the test says it is -- */
static struct { char name[32]; char *data; unsigned len; } files[8];
static bool save_ok = true, online = true, admin = true;
static int fetches, ended, again_as_admin;
static char last_url[600];
static Fetch net;
bool SysIsAdmin(void) { return admin; }
bool SysOnline(void) { return online; }
bool SysAgainAsAdmin(const char *args) { (void)args; again_as_admin++; return true; }
void *SysStart(const char *exe, const char *cmd, const char *dir, bool hidden, char *why, int cap)
{ (void)exe; (void)cmd; (void)dir; (void)hidden; snprintf(why, (size_t)cap, "no programs here"); return NULL; }
bool SysEnded(void *run, unsigned *code, char *why, int cap) { (void)run; (void)code; (void)why; (void)cap; return false; }
void SysLetGo(void *run) { (void)run; }
static int file_at(const char *name)
{
    int i = 0;
    while (i < 8 && files[i].data && strcmp(files[i].name, name)) i++;
    assert(i < 8);
    return i;
}
bool SysHas(const char *name) { return files[file_at(name)].data != NULL; }
char *SysLoad(const char *name, unsigned max, unsigned *len)
{
    int i = file_at(name);
    if (!files[i].data || files[i].len > max) return NULL;
    char *d = malloc(files[i].len + 1); assert(d);
    memcpy(d, files[i].data, files[i].len); d[files[i].len] = 0; *len = files[i].len;
    return d;
}
void SysDrop(const char *name)
{
    int i = file_at(name), n = i;
    if (!files[i].data) return;
    free(files[i].data);
    while (n + 1 < 8 && files[n + 1].data) n++;
    files[i] = files[n]; files[n].data = NULL;
}
bool SysSave(const char *name, const void *data, unsigned len)
{
    if (!save_ok) return false;
    SysDrop(name);
    int i = file_at(name);
    snprintf(files[i].name, sizeof(files[i].name), "%s", name);
    files[i].data = malloc(len + 1); assert(files[i].data);
    memcpy(files[i].data, data, len); files[i].len = len;
    return true;
}
void SysPrune(const char *dir, bool (*keep)(const char *name)) { (void)dir; (void)keep; }
void *FetchStart(const char *url, const char *file, unsigned max)
{
    (void)file; (void)max;
    fetches++; memset(&net, 0, sizeof(net));
    snprintf(last_url, sizeof(last_url), "%s", url);
    return &net;
}
void FetchLook(void *fetch, Fetch *out) { assert(fetch == &net); *out = net; }
void FetchEnd(void *fetch) { if (fetch) { assert(fetch == &net); ended++; } }

static char *read_file(const char *path, UINT32 *len)
{
    FILE *f = fopen(path, "rb"); assert(f); fseek(f, 0, SEEK_END); long n = ftell(f);
    assert(n >= 0); rewind(f); char *p = malloc((size_t)n + 1); assert(p);
    assert(fread(p, 1, (size_t)n, f) == (size_t)n); fclose(f); p[n] = 0; *len = (UINT32)n; return p;
}
/* The fetch in hand ends: @status and @body, or (status 0) it failed */
static bool answer(Store *s, int status, const char *body, UINT32 len)
{
    net.state = status ? FETCH_DONE : FETCH_FAILED;
    net.status = status; net.data = body; net.len = len;
    strcpy(net.error, status ? "" : "connection lost");
    return catalog_tick(s);
}
static bool stage(const Store *s, int st) { return s->catalog_op && s->catalog_stage == st; }
static void complete(Store *s, const char *body, UINT32 len)
{
    catalog_refresh(s); assert(s->catalog_op);
    assert(!catalog_tick(s));                       /* (still busy) */
    assert(answer(s, 200, body, len));
    if (s->catalog_op) {        /* the catalog was taken: the badges fetch fails, keeping the old ones */
        assert(stage(s, CAT_BADGES));
        assert(answer(s, 0, NULL, 0));
    }
    assert(!s->catalog_op);
}
/* A refresh whose catalog and badges downloads both succeed */
static void complete_badges(Store *s, const char *catalog, UINT32 clen, const char *body)
{
    catalog_refresh(s); assert(answer(s, 200, catalog, clen));
    assert(stage(s, CAT_BADGES) && !strcmp(last_url, STORE_BADGES_URL));
    assert(answer(s, 200, body, (UINT32)strlen(body))); assert(!s->catalog_op);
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
        free(b); free(body); return 0;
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
        char id[130], line[96];
        for (int i = 0; i < c->count; i++) {
            const StoreApp *a = &c->apps[i];
            Record r = { .version = "" };
            look(i);
            printf("%s: before=%d", a->name, app_update(a) != NULL);       /* no record: no update */
            set_msg(&s, i, "Installed");                                    /* the Store installed it */
            store_app_id(a, id, sizeof(id));
            record_read(id, &r);
            printf(" key=%s version=%s source=%s", id, r.version, r.source);
            printf(" installed=%d", app_update(a) != NULL);
            strcpy(r.version, "0.1");                                     /* an older one installed */
            if (r.id[0]) record_write(&r);
            look(i);
            s.msg[i][0] = 0;
            status_line(&s, i, line, sizeof(line));
            printf(" old=%d button=%d line=%s", app_update(a) != NULL, row_button(&s, i), line);
            printf(" updates=%d", updates_count());
            s.page = PG_UPDATES; printf(" listed=%d", on_page(&s, a));   /* the Updates page lists it */
            s.page = PG_HOME;
            record_delete(id); look(i);
            printf(" removed=%d\n", there(a)->have[0] != 0);
        }
        free(c); free(body); return 0;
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
        free(c); free(body); return 0;
    }
    if (argc == 2) {
        if (!c) { free(body); return 1; }
        printf("%d\n", c->count);
        for (int i = 0; i < c->count; i++) printf("%s\n", c->apps[i].name);
        free(c); free(body); return 0;
    }
    assert(c); int original_count = c->count; char original_first[81] = "";
    if (original_count) strcpy(original_first, c->apps[0].name);
    free(c); SysSave("default-catalog.json", body, len);
    Store s = {0}; s.dl = s.unpack_i = s.detail = s.remove_i = -1;
    assert(catalog_load(&s)); assert(N_APPS == original_count);
    if (original_count) assert(!strcmp(g_catalog[0].name, original_first));
    StoreCatalog *old = g_store_catalog;
    online = false; catalog_refresh(&s); assert(!s.catalog_op && g_store_catalog == old); online = true;
    s.dl = 0; catalog_refresh(&s); assert(!s.catalog_op); s.dl = -1;
    s.unpack = &s; catalog_refresh(&s); assert(!s.catalog_op); s.unpack = NULL;
    const char *own = "http://example.org/list.json";
    SysSave("catalog-url.txt", own, (unsigned)strlen(own));
    catalog_refresh(&s); assert(!s.catalog_op);
    /* the list from a channel of one's own (no nightly catalog first) */
    own = "https://example.org/catalog.json\r\n"; SysSave("catalog-url.txt", own, (unsigned)strlen(own));
    catalog_refresh(&s); assert(stage(&s, CAT_LIST) && !strcmp(last_url, "https://example.org/catalog.json"));
    assert(answer(&s, 0, NULL, 0)); assert(!s.catalog_op && g_store_catalog == old);
    complete(&s, "{}", 2); assert(g_store_catalog == old && !SysHas("catalog.json"));
    save_ok = false; complete(&s, body, len); assert(g_store_catalog == old && !SysHas("catalog.json")); save_ok = true;
    catalog_refresh(&s); assert(answer(&s, 404, "", 0)); assert(!s.catalog_op && g_store_catalog == old);
    complete(&s, body, len); assert(g_store_catalog != old && SysHas("catalog.json"));
    int saved = file_at("catalog.json");
    assert(files[saved].len == len && !memcmp(files[saved].data, body, len));
    if (original_count) assert(!strcmp(g_catalog[0].name, original_first));
    old = g_store_catalog;
    complete(&s, "{\"schema_version\":1,\"apps\":[]}", 30);
    assert(g_store_catalog != old && N_APPS == 0); /* independent list replacement */
    assert(catalog_load(&s)); assert(N_APPS == 0); /* saved copy survives reopening */
    old = g_store_catalog;
    complete(&s, "broken", 6); assert(g_store_catalog == old && N_APPS == 0);
    files[file_at("catalog.json")].data[0] = '!';
    assert(catalog_load(&s)); assert(N_APPS == original_count); /* damaged cache -> offline fallback */
    /* badges: fetched after the catalog, kept when that fetch fails, read back offline */
    const char *nightly = "{\"schema_version\":1,\"date\":\"2026-10-14\",\"commit\":\"549c6c7\","
                          "\"apps\":[{\"name\":\"7-zip\",\"result\":\"passed\",\"rating\":\"Gold\"}]}";
    complete_badges(&s, body, len, nightly);
    assert(SysHas("badges.json") && g_store_badges && g_store_badges->count == 1);
    assert(store_badge(g_store_badges, "7-Zip") && !store_badge(g_store_badges, "Krita"));
    StoreBadges *kept = g_store_badges;
    complete_badges(&s, body, len, "{\"schema_version\":1,\"apps\":[]}");   /* invalid: no date */
    assert(g_store_badges == kept && !strcmp(s.catalog_msg, "Catalog updated; badges kept"));
    free(g_store_badges); g_store_badges = NULL;
    assert(catalog_load(&s)); assert(g_store_badges && g_store_badges->count == 1);
    free(g_store_badges); g_store_badges = NULL; SysDrop("badges.json");
    SysDrop("catalog-url.txt");
    /* the default channel: the nightly run's schema 2 catalog first, with
     * its own badges; a schema 1 answer there, or none, falls back to the
     * list (then the badges), which takes the nightly copy off the disk */
    if (argc == 4) {
        UINT32 nlen; char *nbody = read_file(argv[3], &nlen);
        catalog_refresh(&s); assert(stage(&s, CAT_NIGHTLY) && !strcmp(last_url, STORE_CATALOG2_URL));
        assert(answer(&s, 200, nbody, nlen));
        assert(!s.catalog_op && SysHas("catalog-2.json") && g_store_catalog->schema == 2 && g_store_badges && g_badges_own);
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
        catalog_refresh(&s); assert(answer(&s, 200, body, len));
        assert(stage(&s, CAT_LIST) && !strcmp(last_url, STORE_CHANNEL));
        assert(g_store_catalog->schema == 2 && SysHas("catalog-2.json"));
        assert(answer(&s, 200, body, len));
        assert(stage(&s, CAT_BADGES) && g_store_catalog->schema == 1 && !SysHas("catalog-2.json") && !g_badges_own);
        assert(answer(&s, 0, NULL, 0)); assert(!s.catalog_op);
        /* no nightly catalog at all: the same */
        catalog_refresh(&s); assert(answer(&s, 404, "", 0)); assert(stage(&s, CAT_LIST));
        assert(answer(&s, 0, NULL, 0));
        assert(!s.catalog_op && !strcmp(s.catalog_msg, "Refresh failed; keeping catalog"));
        free(nbody);
    }
    /* Get on a program that requires others: they are queued first (7-Zip
     * ahead, as nothing here has it), the first one's download starts, and
     * Cancel ends the queue; a refresh waits for a queue */
    int tyrian = find_app("OpenTyrian");
    assert(tyrian >= 0 && g_catalog[tyrian].nreq == 2);
    assert(queue_start(&s, tyrian, false));
    assert(s.qn == 4 && q_app(&s) == tyrian && s.dl == s.q[0] && !strcmp(g_catalog[s.q[0]].name, "7-Zip"));
    assert(!strcmp(g_catalog[s.q[1]].name, "Mesa 3D") && !strcmp(g_catalog[s.q[2]].name, "DXVK"));
    assert(!strncmp(s.msg[tyrian], "Getting 7-Zip first (1 of 3)...", 31));
    assert(row_button(&s, tyrian) == BTN_CANCEL);
    catalog_refresh(&s); assert(!s.catalog_op);
    press(&s, tyrian); assert(!s.qn && s.dl < 0 && !s.msg[tyrian][0]);
    /* a server's 503 is tried again from the catalog's address, a 404 is not */
    int seven = find_app("7-Zip");
    dl_start(&s, seven); assert(s.dl == seven && !strcmp(last_url, g_catalog[seven].url));
    net.state = FETCH_DONE; net.status = 503; strcpy(net.host, "example.org");
    assert(dl_tick(&s) && s.phase == DL_RETRY && s.attempt == 2);
    assert(!strcmp(s.msg[seven], "example.org replied 503; trying again (2 of 3)..."));
    s.retry_at = 0; assert(dl_tick(&s) && s.phase == DL_FETCH);
    net.state = FETCH_DONE; net.status = 404; strcpy(net.host, "example.org");
    assert(dl_tick(&s) && s.dl < 0 && s.bad[seven] && !strcmp(s.msg[seven], "Failed: example.org replied 404"));
    /* the Terminal's commands */
    assert(!strcmp(command(&s, "install No Such Program"), "There is no such program in the App Store."));
    assert(!strcmp(command(&s, "update"), "No updates.") && !strcmp(command(&s, "remove 7-zip"), "It is not installed."));
    /* a standard user's App Store starts again as administrator to install */
    admin = false; downloads_present = true;
    command(&s, "install 7-Zip"); assert(again_as_admin == 1 && s.closing); admin = true;
    /* closing ends the refresh in hand */
    Store *closing = calloc(1, sizeof(*closing)); closing->dl = closing->unpack_i = -1;
    catalog_refresh(closing); assert(closing->catalog_op);
    WND window = {0}; window.user = closing;
    int before_close = ended; store_close(&window);
    assert(ended == before_close + 1 && !window.user);
    assert(fetches > 0);
    free(g_store_catalog); g_store_catalog = NULL; free(body);
    puts("refresh and offline fallback checks passed"); return 0;
}
