/*
 * ntfs_format.c — a new NTFS volume (ntfs_format.h)
 *
 * It is laid out as Windows and mkntfs lay theirs out: 4 KiB clusters,
 * 1 KiB records, 4 KiB index blocks; the system files in records 0-11
 * ($MFT ... $Extend), 12-15 reserved, $Quota, $ObjId and $Reparse in 24-26
 * under $Extend.  Security descriptors are kept in $Secure: 0x100 for the
 * system files (read-only to SYSTEM and Administrators), 0x101 for $Secure
 * and $Extend, and 0x102 for the root directory and what is made under it
 * (full control for SYSTEM, Administrators and whoever creates a file,
 * change for Authenticated Users, read and run for Users, all inherited,
 * as Windows sets C:\).  $LogFile starts empty (all 0xFF).
 *
 * The records are written with the kernel's NTFS code, which this file is
 * built with (kernel/fs/ntfs.c, whole, so what that keeps to itself is
 * here too).  The kernel itself makes no NTFS volume.
 */
#include "../../kernel/fs/ntfs.c"
#include "ntfs_format.h"
#include "ntfs_upcase.h"

#define FMT_RECORDS     64                 /* the MFT's first records */
#define SD_SYSTEM       0x100u
#define SD_EXTEND       0x101u
#define SD_ROOT         0x102u

static const UINT8 g_sid_system[]  = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };                 /* S-1-5-18 */
static const UINT8 g_sid_admins[]  = { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x20, 2, 0, 0 }; /* S-1-5-32-544 */
static const UINT8 g_sid_users[]   = { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x21, 2, 0, 0 }; /* S-1-5-32-545 */
static const UINT8 g_sid_authusr[] = { 1, 1, 0, 0, 0, 0, 0, 5, 11, 0, 0, 0 };                 /* S-1-5-11 */
static const UINT8 g_sid_creator[] = { 1, 1, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0 };                  /* S-1-3-0: CREATOR OWNER */

typedef struct { UINT8 flags; UINT32 mask; const UINT8 *sid; UINT32 sid_len; } FmtAce;

/* A self-relative security descriptor: owner and group Administrators, a DACL of @aces */
static UINT32 build_sd(UINT8 *out, const FmtAce *aces, int n)
{
    UINT32 o = 0x14, acl = o;
    o += 8;
    for (int i = 0; i < n; i++) {
        UINT32 sz = 8 + aces[i].sid_len;
        out[o] = 0;                                              /* ACCESS_ALLOWED_ACE_TYPE */
        out[o + 1] = aces[i].flags;
        wr16(out + o + 2, (UINT16)sz);
        wr32(out + o + 4, aces[i].mask);
        memcpy(out + o + 8, aces[i].sid, aces[i].sid_len);
        o += sz;
    }
    out[acl] = 2; out[acl + 1] = 0;                              /* ACL_REVISION */
    wr16(out + acl + 2, (UINT16)(o - acl));
    wr16(out + acl + 4, (UINT16)n);
    wr16(out + acl + 6, 0);
    UINT32 owner = o;
    memcpy(out + o, g_sid_admins, sizeof(g_sid_admins)); o += sizeof(g_sid_admins);
    UINT32 group = o;
    memcpy(out + o, g_sid_admins, sizeof(g_sid_admins)); o += sizeof(g_sid_admins);
    out[0] = 1; out[1] = 0;
    wr16(out + 2, 0x8004);                                       /* SE_SELF_RELATIVE | SE_DACL_PRESENT */
    wr32(out + 4, owner);
    wr32(out + 8, group);
    wr32(out + 0xC, 0);
    wr32(out + 0x10, acl);
    return o;
}

/* A view index's root ($SDH, $SII, $O, $Q, $R): @entries already laid out */
static UINT32 view_root(UINT8 *out, UINT32 collation, UINT32 bsize, const UINT8 *entries, UINT32 elen)
{
    memset(out, 0, 0x20 + elen + 0x10);
    wr32(out, 0);                                                /* indexes no attribute */
    wr32(out + 4, collation);
    wr32(out + 8, bsize);
    out[0xC] = 1;
    wr32(out + 0x10, 0x10);
    wr32(out + 0x14, 0x10 + elen + 0x10);
    wr32(out + 0x18, 0x10 + elen + 0x10);
    if (elen) memcpy(out + 0x20, entries, elen);
    memcpy(out + 0x20 + elen, g_end_leaf, 0x10);
    return 0x20 + elen + 0x10;
}

/* A record header for record @r: in use with @flags (0: free) */
static void fmt_record(NtfsVol *v, UINT8 *rec, UINT64 r, UINT16 flags, UINT16 seq, UINT16 links)
{
    memset(rec, 0, v->rec_size);
    memcpy(rec, "FILE", 4);
    wr16(rec + 4, 0x30);
    wr16(rec + 6, (UINT16)(v->rec_size / BLOCK_SECTOR + 1));
    wr16(rec + 0x10, seq);
    wr16(rec + 0x12, links);
    UINT16 aoff = (UINT16)align8(0x30 + 2 * (v->rec_size / BLOCK_SECTOR + 1));
    wr16(rec + 0x14, aoff);
    wr16(rec + 0x16, flags);
    wr32(rec + aoff, AT_END);
    wr32(rec + 0x18, aoff + 8u);
    wr32(rec + 0x1C, v->rec_size);
    wr32(rec + 0x2C, (UINT32)r);
}

static void fmt_si(NtfsVol *v, UINT8 *rec, UINT64 t, UINT32 attrs, UINT32 sec)
{
    UINT8 si[0x48], a[0x80];
    memset(si, 0, sizeof(si));
    wr64(si, t); wr64(si + 8, t); wr64(si + 0x10, t); wr64(si + 0x18, t);
    wr32(si + 0x20, attrs);
    wr32(si + 0x34, sec);
    insert_attr(v, rec, a, make_resident(a, AT_STANDARD_INFO, NULL, 0, si, sizeof(si), 0));
}

/* The $FILE_NAME of a system file in @parent (Win32 and DOS name); its value in @fn */
static UINT32 fmt_fn(NtfsVol *v, UINT8 *rec, UINT8 *fn, UINT64 parent_ref, const char *name, UINT32 flags,
                     UINT64 t, UINT64 alloc, UINT64 size)
{
    UINT16 w[32];
    int n = utf8_to_utf16(name, w, 32);
    UINT32 len = make_fn(fn, parent_ref, w, (UINT32)n, false, t, alloc, size);
    wr32(fn + 0x38, flags);
    fn[0x41] = 3;
    UINT8 a[0x100];
    insert_attr(v, rec, a, make_resident(a, AT_FILE_NAME, NULL, 0, fn, len, 1));
    return len;
}

/* A non-resident attribute for @s (all of it initialised) */
static bool fmt_nonres(NtfsVol *v, UINT8 *rec, UINT32 type, const UINT16 *name, UINT32 nlen, const Stream *s,
                       UINT64 size)
{
    UINT8 a[0x100];
    UINT64 alloc = 0;
    for (UINT32 i = 0; i < s->nruns; i++) alloc += s->runs[i].len * v->cluster;
    UINT32 len = make_nonresident(v, a, sizeof(a), type, name, nlen, s, alloc, size);
    return len && insert_attr(v, rec, a, len);
}

/* @n clusters at @lcn into @s (marked used) */
static bool fmt_take(NtfsVol *v, Stream *s, UINT64 lcn, UINT64 n)
{
    for (UINT64 c = 0; c < n; c++) set_bit(v->cmap, lcn + c, true);
    v->nfree -= n;
    return add_run(s, 0, lcn, n);
}

static const struct { const char *name; UINT32 type, flags; INT64 min, max; } g_attrdef[] = {
    { "$STANDARD_INFORMATION", 0x10,  0x40, 48, 72 },
    { "$ATTRIBUTE_LIST",       0x20,  0x80, 0, -1 },
    { "$FILE_NAME",            0x30,  0x42, 68, 578 },
    { "$OBJECT_ID",            0x40,  0x40, 0, 256 },
    { "$SECURITY_DESCRIPTOR",  0x50,  0x80, 0, -1 },
    { "$VOLUME_NAME",          0x60,  0x40, 2, 256 },
    { "$VOLUME_INFORMATION",   0x70,  0x40, 12, 12 },
    { "$DATA",                 0x80,  0x00, 0, -1 },
    { "$INDEX_ROOT",           0x90,  0x40, 0, -1 },
    { "$INDEX_ALLOCATION",     0xA0,  0x80, 0, -1 },
    { "$BITMAP",               0xB0,  0x80, 0, -1 },
    { "$REPARSE_POINT",        0xC0,  0x80, 0, 16384 },
    { "$EA_INFORMATION",       0xD0,  0x40, 8, 8 },
    { "$EA",                   0xE0,  0x00, 0, 65536 },
    { "$LOGGED_UTILITY_STREAM", 0x100, 0x80, 0, 65536 },
};


static const UINT16 g_name_bad[] = { '$', 'B', 'a', 'd' }, g_name_o[] = { '$', 'O' }, g_name_q[] = { '$', 'Q' },
                    g_name_r[] = { '$', 'R' };

/* Write @len bytes of @data (zero-padded to whole clusters) to @s from its start */
static bool fmt_write(NtfsVol *v, const Stream *s, const void *data, UINT64 len)
{
    UINT64 full = len - len % v->cluster;
    if (full && !write_raw(v, s, 0, data, full)) return false;
    if (len == full) return true;
    UINT8 *tail = kzalloc(v->cluster);
    if (!tail) return false;
    memcpy(tail, (const UINT8 *)data + full, len - full);
    bool ok = write_raw(v, s, full, tail, v->cluster);
    kfree(tail);
    return ok;
}

bool NtfsFormat(BlockDev *dev, UINT64 lba, UINT64 sectors, const char *label, UINT64 serial)
{
    const UINT32 cluster = 4096, rec_size = 1024, bsize = 4096;
    if (sectors < (32ull << 20) / BLOCK_SECTOR || lba + sectors > dev->sectors) return false;
    UINT64 clusters = (sectors - 1) * BLOCK_SECTOR / cluster;    /* (the last sector: the backup boot sector) */
    NtfsVol *v = kzalloc(sizeof(NtfsVol));
    UINT8 *rec = kmalloc(rec_size), *buf = NULL, *big = NULL;
    bool ok = false;
    Ent *ents = NULL;
    UINT32 nents = 0;
    Stream s_log, s_ad, s_up, s_sds, s_bad, s_boot, s_mirr;
    memset(&s_log, 0, sizeof(Stream)); memset(&s_ad, 0, sizeof(Stream)); memset(&s_up, 0, sizeof(Stream));
    memset(&s_sds, 0, sizeof(Stream)); memset(&s_bad, 0, sizeof(Stream)); memset(&s_boot, 0, sizeof(Stream));
    memset(&s_mirr, 0, sizeof(Stream));
    if (!v || !rec || !(v->bounce = kmalloc(BOUNCE)) || !(buf = kzalloc(64 * 1024))) goto out;
    v->dev = dev; v->base = lba; v->cluster = cluster; v->rec_size = rec_size; v->idx_size = bsize;
    v->total = clusters * cluster;
    v->clusters = clusters;
    v->nfree = clusters;
    v->cbm.size = v->cbm.init_size = (clusters + 63) / 64 * 8;
    if (!(v->cmap = kzalloc(v->cbm.size + cluster))) goto out;
    v->upcase_n = 65536;
    if (!(v->upcase = kmalloc(65536 * 2))) goto out;
    for (UINT32 c = 0; c < 65536; c++) v->upcase[c] = (UINT16)c;
    for (UINT32 i = 0; i < sizeof(g_ntfs_upcase) / sizeof(g_ntfs_upcase[0]); i++)
        for (UINT32 c = g_ntfs_upcase[i].first; c <= g_ntfs_upcase[i].last; c += g_ntfs_upcase[i].stride)
            v->upcase[c] = (UINT16)(c + g_ntfs_upcase[i].delta);

    /* Where things go: $Boot 0-1, the MFT bitmap 2, the MFT from 4,
     * $MFTMirr and $LogFile in the middle, the rest after the MFT */
    UINT64 mft_lcn = 4, mft_clusters = FMT_RECORDS * rec_size / cluster;
    UINT64 log_bytes = v->total / 100;
    if (log_bytes < (2u << 20)) log_bytes = 2u << 20;
    if (log_bytes > (64u << 20)) log_bytes = 64u << 20;
    UINT64 log_clusters = log_bytes / cluster, mirr_lcn = clusters / 2;
    if (!fmt_take(v, &s_boot, 0, 2) || !fmt_take(v, &v->mbm, 2, 1) || !fmt_take(v, &v->mft, mft_lcn, mft_clusters) ||
        !fmt_take(v, &s_mirr, mirr_lcn, 1) || !fmt_take(v, &s_log, mirr_lcn + 1, log_clusters)) goto out;
    v->hint = mft_lcn + mft_clusters;
    UINT64 bm_clusters = (v->cbm.size + cluster - 1) / cluster;
    UINT32 sds_used = 0;
    UINT8 *sds = kzalloc(SDS_MIRROR + 4096);
    if (!sds) goto out;
    if (!alloc_clusters(v, &v->cbm, 0, bm_clusters) || !alloc_clusters(v, &s_ad, 0, 1) ||
        !alloc_clusters(v, &s_up, 0, 65536 * 2 / cluster)) { kfree(sds); goto out; }
    v->mft.size = v->mft.init_size = (UINT64)FMT_RECORDS * rec_size;
    v->mbm.size = v->mbm.init_size = FMT_RECORDS / 8;
    v->mmap_bytes = cluster;
    v->mmap = kzalloc(cluster);
    v->mirr_lcn = mirr_lcn;
    v->mirr_n = 4;

    /* $Secure's descriptors */
    static const FmtAce sys_aces[] = {
        { 0, 0x120089, g_sid_system, sizeof(g_sid_system) }, { 0, 0x120089, g_sid_admins, sizeof(g_sid_admins) } };
    static const FmtAce ext_aces[] = {
        { 0, 0x12019F, g_sid_system, sizeof(g_sid_system) }, { 0, 0x12019F, g_sid_admins, sizeof(g_sid_admins) } };
    static const FmtAce root_aces[] = {
        { 3, 0x1F01FF, g_sid_system, sizeof(g_sid_system) }, { 3, 0x1F01FF, g_sid_admins, sizeof(g_sid_admins) },
        { 0xB, 0x10000000, g_sid_creator, sizeof(g_sid_creator) },     /* (inherit only: GENERIC_ALL) */
        { 3, 0x1301BF, g_sid_authusr, sizeof(g_sid_authusr) }, { 3, 0x1200A9, g_sid_users, sizeof(g_sid_users) } };
    struct { const FmtAce *a; int n; } sdl[3] = { { sys_aces, 2 }, { ext_aces, 2 }, { root_aces, 5 } };
    UINT8 sii[3 * 0x30], sdh[3 * 0x38];
    UINT32 sii_len = 0, sdh_len = 0;
    UINT32 hashes[3], offs[3], lens[3];
    for (int i = 0; i < 3; i++) {
        UINT8 *e = sds + sds_used;
        UINT32 n = build_sd(e + 0x14, sdl[i].a, sdl[i].n);
        hashes[i] = sd_hash(e + 0x14, n);
        offs[i] = sds_used;
        lens[i] = 0x14 + n;
        wr32(e, hashes[i]);
        wr32(e + 4, SD_SYSTEM + (UINT32)i);
        wr64(e + 8, sds_used);
        wr32(e + 0x10, lens[i]);
        sds_used = (sds_used + lens[i] + 15) & ~15u;
    }
    for (int i = 0; i < 3; i++) {                                /* $SII by id; $SDH by hash, then id */
        UINT32 id = SD_SYSTEM + (UINT32)i;
        sii_len += view_entry(sii + sii_len, &id, 4, sds + offs[i], 0x14, 0);
    }
    int order[3] = { 0, 1, 2 };
    for (int i = 0; i < 3; i++)
        for (int j = i + 1; j < 3; j++)
            if (hashes[order[j]] < hashes[order[i]]) { int t = order[i]; order[i] = order[j]; order[j] = t; }
    for (int k = 0; k < 3; k++) {
        int i = order[k];
        UINT32 key[2] = { hashes[i], SD_SYSTEM + (UINT32)i };
        UINT32 at = sdh_len;
        sdh_len += view_entry(sdh + sdh_len, key, 8, sds + offs[i], 0x14, 4);
        wr16(sdh + at + 0x10 + 8 + 0x14, 'I');                   /* (the padding Windows writes: "II") */
        wr16(sdh + at + 0x10 + 8 + 0x16, 'I');
    }
    UINT64 sds_size = SDS_MIRROR + sds_used;
    memcpy(sds + SDS_MIRROR, sds, sds_used);
    if (!alloc_clusters(v, &s_sds, 0, (sds_size + cluster - 1) / cluster)) { kfree(sds); goto out; }

    /* $Bad: every cluster, sparse */
    if (!add_run(&s_bad, 0, SPARSE, clusters)) { kfree(sds); goto out; }

    /* The data of the system files */
    UINT64 t = now_ft();
    bool w = fmt_write(v, &s_sds, sds, sds_size);
    kfree(sds);
    big = kmalloc(65536 * 2 > 2560 ? 65536 * 2 : 2560);
    if (!w || !big) goto out;
    memcpy(big, v->upcase, 65536 * 2);
    if (!fmt_write(v, &s_up, big, 65536 * 2)) goto out;
    memset(big, 0, 2560);
    for (UINT32 i = 0; i < sizeof(g_attrdef) / sizeof(g_attrdef[0]); i++) {
        UINT8 *e = big + 160 * i;
        for (int k = 0; g_attrdef[i].name[k]; k++) wr16(e + 2 * k, (UINT8)g_attrdef[i].name[k]);
        wr32(e + 128, g_attrdef[i].type);
        wr32(e + 140, g_attrdef[i].flags);
        wr64(e + 144, (UINT64)g_attrdef[i].min);
        wr64(e + 152, (UINT64)g_attrdef[i].max);
    }
    if (!fmt_write(v, &s_ad, big, 2560)) goto out;
    memset(buf, 0xFF, 64 * 1024);
    for (UINT64 o = 0; o < log_clusters * cluster; o += 64 * 1024)
        if (!write_raw(v, &s_log, o, buf, log_clusters * cluster - o < 64 * 1024 ? log_clusters * cluster - o : 64 * 1024))
            goto out;

    /* The records */
    UINT64 root_ref = 5 | (5ull << 48);
    UINT8 fn[0x42 + 64];
    struct { UINT64 r; const char *name; } names[12];
    UINT32 nnames = 0;
    for (UINT64 r = 0; r < FMT_RECORDS; r++) {
        bool used = r < 16 || (r >= 24 && r <= 26);
        UINT16 seq = r == 0 ? 1 : r < 16 ? (UINT16)r : 1;
        UINT16 rflags = !used ? 0 : r == 5 || r == 11 ? 3 : r == 9 ? 9 : r >= 24 ? 0xD : 1;
        fmt_record(v, rec, r, rflags, seq, used && (r < 12 || r >= 24) ? 1 : 0);
        if (used) {
            UINT32 sec = r == 5 ? SD_ROOT : r == 9 || r == 11 || r >= 24 ? SD_EXTEND : SD_SYSTEM;
            UINT32 sattr = r == 9 ? 0x20000006u : r >= 24 ? 0x20000026u : 0x6u;
            fmt_si(v, rec, t, sattr, sec);
        }
        const char *name = NULL;
        UINT32 fflags = 0x6;
        UINT64 alloc = 0, size = 0;
        switch (r) {
        case 0:  name = "$MFT"; alloc = size = (UINT64)FMT_RECORDS * rec_size; break;
        case 1:  name = "$MFTMirr"; alloc = size = cluster; break;
        case 2:  name = "$LogFile"; alloc = size = log_clusters * cluster; break;
        case 3:  name = "$Volume"; break;
        case 4:  name = "$AttrDef"; alloc = cluster; size = 2560; break;
        case 5:  name = "."; fflags = 0x10000006u; break;
        case 6:  name = "$Bitmap"; alloc = bm_clusters * cluster; size = v->cbm.size; break;
        case 7:  name = "$Boot"; alloc = size = 2 * cluster; break;
        case 8:  name = "$BadClus"; break;
        case 9:  name = "$Secure"; fflags = 0x20000006u; break;
        case 10: name = "$UpCase"; alloc = size = 65536 * 2; break;
        case 11: name = "$Extend"; fflags = 0x10000006u; break;
        case 24: name = "$Quota"; fflags = 0x20000026u; break;
        case 25: name = "$ObjId"; fflags = 0x20000026u; break;
        case 26: name = "$Reparse"; fflags = 0x20000026u; break;
        }
        UINT32 fnlen = 0;
        if (name) fnlen = fmt_fn(v, rec, fn, r >= 24 ? (11 | (11ull << 48)) : root_ref, name, fflags, t, alloc, size);
        UINT8 a[0x200];
        bool good = true;
        switch (r) {
        case 0:  good = fmt_nonres(v, rec, AT_DATA, NULL, 0, &v->mft, v->mft.size) &&
                        fmt_nonres(v, rec, AT_BITMAP, NULL, 0, &v->mbm, v->mbm.size); break;
        case 1:  good = fmt_nonres(v, rec, AT_DATA, NULL, 0, &s_mirr, cluster); break;
        case 2:  good = fmt_nonres(v, rec, AT_DATA, NULL, 0, &s_log, log_clusters * cluster); break;
        case 3: {
            UINT16 wl[64];
            int ln = label ? utf8_to_utf16(label, wl, 32) : 0;
            if (ln < 0) ln = 0;
            insert_attr(v, rec, a, make_resident(a, AT_VOLUME_NAME, NULL, 0, wl, 2u * (UINT32)ln, 0));
            UINT8 vi[12] = { 0 };
            vi[8] = 3; vi[9] = 1;                                /* NTFS 3.1, not dirty */
            insert_attr(v, rec, a, make_resident(a, AT_VOLUME_INFORMATION, NULL, 0, vi, 12, 0));
            insert_attr(v, rec, a, make_resident(a, AT_DATA, NULL, 0, NULL, 0, 0));
            break;
        }
        case 4:  good = fmt_nonres(v, rec, AT_DATA, NULL, 0, &s_ad, 2560); break;
        case 6:  good = fmt_nonres(v, rec, AT_DATA, NULL, 0, &v->cbm, v->cbm.size); break;
        case 7:  good = fmt_nonres(v, rec, AT_DATA, NULL, 0, &s_boot, 2 * cluster); break;
        case 8:
            insert_attr(v, rec, a, make_resident(a, AT_DATA, NULL, 0, NULL, 0, 0));
            good = fmt_nonres(v, rec, AT_DATA, g_name_bad, 4, &s_bad, clusters * cluster);
            break;
        case 9: {
            good = fmt_nonres(v, rec, AT_DATA, g_name_sds, 4, &s_sds, sds_size);
            UINT8 rv[0x200];
            UINT32 n = view_root(rv, 0x12, bsize, sdh, sdh_len);
            good = good && insert_attr(v, rec, a, make_resident(a, AT_INDEX_ROOT, g_name_sdh, 4, rv, n, 0));
            n = view_root(rv, 0x10, bsize, sii, sii_len);
            good = good && insert_attr(v, rec, a, make_resident(a, AT_INDEX_ROOT, g_name_sii, 4, rv, n, 0));
            break;
        }
        case 10: good = fmt_nonres(v, rec, AT_DATA, NULL, 0, &s_up, 65536 * 2); break;
        case 5: case 11: {                                       /* empty for now: filled in below */
            UINT8 rv[0x30];
            memset(rv, 0, sizeof(rv));
            wr32(rv, AT_FILE_NAME);
            wr32(rv + 4, 1);                                     /* COLLATION_FILE_NAME */
            wr32(rv + 8, bsize);
            rv[0xC] = 1;
            wr32(rv + 0x10, 0x10); wr32(rv + 0x14, 0x20); wr32(rv + 0x18, 0x20);
            memcpy(rv + 0x20, g_end_leaf, 0x10);
            good = insert_attr(v, rec, a, make_resident(a, AT_INDEX_ROOT, I30, 4, rv, 0x30, 0)) != NULL;
            break;
        }
        case 12: case 13: case 14: case 15:
            insert_attr(v, rec, a, make_resident(a, AT_DATA, NULL, 0, NULL, 0, 0));
            break;
        case 24: {                                               /* $Quota: the default limits, and Administrators */
            UINT8 rv[0x200], e[0xC0], q[0x40];
            UINT32 el = 0, owner = 0x100;
            el += view_entry(e + el, g_sid_admins, sizeof(g_sid_admins), &owner, 4, 0);
            UINT32 n = view_root(rv, 0x11, bsize, e, el);
            good = insert_attr(v, rec, a, make_resident(a, AT_INDEX_ROOT, g_name_o, 2, rv, n, 0)) != NULL;
            memset(q, 0, sizeof(q));
            wr32(q, 2); wr32(q + 4, 1);                          /* version 2, default limits */
            wr64(q + 0x10, t);
            wr64(q + 0x18, ~0ull); wr64(q + 0x20, ~0ull);        /* no threshold, no limit */
            el = 0;
            UINT32 id = 1;
            el += view_entry(e + el, &id, 4, q, 0x30, 0);
            memcpy(q + 0x30, g_sid_admins, sizeof(g_sid_admins));
            id = 0x100;
            el += view_entry(e + el, &id, 4, q, 0x40, 0);
            n = view_root(rv, 0x10, bsize, e, el);
            good = good && insert_attr(v, rec, a, make_resident(a, AT_INDEX_ROOT, g_name_q, 2, rv, n, 0));
            break;
        }
        case 25: case 26: {
            UINT8 rv[0x40];
            UINT32 n = view_root(rv, 0x13, bsize, NULL, 0);
            good = insert_attr(v, rec, a, make_resident(a, AT_INDEX_ROOT, r == 25 ? g_name_o : g_name_r, 2, rv, n, 0))
                   != NULL;
            break;
        }
        }
        if (!good || !write_record(v, r, rec)) goto out;
        if (used) set_bit(v->mmap, r, true);
        if (name && r < 24 && r != 5) { names[nnames].r = r; names[nnames].name = name; nnames++; }
        (void)fnlen;
    }

    /* The root's and $Extend's indexes */
    for (int pass = 0; pass < 2; pass++) {
        UINT64 dir = pass ? 11 : 5;
        nents = 0;
        ents = NULL;
        for (UINT64 r = 0; r < FMT_RECORDS; r++) {
            bool child = pass ? r >= 24 && r <= 26 : (r < 12);
            if (!child || !read_record_any(v, r, rec)) continue;
            const UINT8 *fa = next_attr(rec, rec_size, NULL, AT_FILE_NAME);
            if (!fa) continue;
            Ent e = make_entry(seq_ref(rec, r), fa + rd16(fa + 0x14), rd32(fa + 0x10));
            if (!e.e || !ents_insert(v, &ents, &nents, e)) { kfree(e.e); goto out; }
        }
        if (!read_record_any(v, dir, rec) || !write_index(v, dir, rec, ents, nents)) goto out;
        ents_free(ents, nents);
        ents = NULL;
    }
    (void)names;

    /* The bitmaps, then the boot sectors */
    if (!fmt_write(v, &v->cbm, v->cmap, v->cbm.size) || !write_raw(v, &v->mbm, 0, v->mmap, cluster)) goto out;
    memset(buf, 0, BLOCK_SECTOR);
    UINT8 *bs = buf;
    bs[0] = 0xEB; bs[1] = 0x52; bs[2] = 0x90;
    memcpy(bs + 3, "NTFS    ", 8);
    wr16(bs + 0x0B, BLOCK_SECTOR);
    bs[0x0D] = (UINT8)(cluster / BLOCK_SECTOR);
    bs[0x15] = 0xF8;
    wr16(bs + 0x18, 63);
    wr16(bs + 0x1A, 255);
    wr32(bs + 0x1C, (UINT32)lba);
    wr32(bs + 0x24, 0x00800080);
    wr64(bs + 0x28, sectors - 1);
    wr64(bs + 0x30, mft_lcn);
    wr64(bs + 0x38, mirr_lcn);
    bs[0x40] = 0xF6;                                             /* records: 2^10 bytes */
    bs[0x44] = 1;                                                /* index blocks: 1 cluster */
    wr64(bs + 0x48, serial);
    bs[0x54] = 0xF4; bs[0x55] = 0xEB; bs[0x56] = 0xFD;           /* (not bootable: hlt; jmp $-1) */
    bs[510] = 0x55; bs[511] = 0xAA;
    if (!dev->write(dev, lba, 1, bs) || !dev->write(dev, lba + sectors - 1, 1, bs)) goto out;
    ok = !dev->flush || dev->flush(dev);
    kprintf("[NTFS] %s: formatted \"%s\" at LBA %llu, %llu MiB\n", dev->name, label ? label : "",
            (unsigned long long)lba, (unsigned long long)(v->total >> 20));
out:
    if (ents) ents_free(ents, nents);
    stream_free(&s_log); stream_free(&s_ad); stream_free(&s_up); stream_free(&s_sds); stream_free(&s_bad);
    stream_free(&s_boot); stream_free(&s_mirr);
    if (v) {
        stream_free(&v->cbm); stream_free(&v->mbm); stream_free(&v->mft);
        kfree(v->cmap); kfree(v->mmap); kfree(v->upcase); kfree(v->bounce);
        kfree(v);
    }
    kfree(rec); kfree(buf); kfree(big);
    return ok;
}
