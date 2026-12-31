/*
 * inflate.c — zlib streams (see inflate.h)
 */

#include "inflate.h"
#include "string.h"
#include "../mm/vmm.h"

/* -----------------------------------------------------------------------
 * Inflate
 * ----------------------------------------------------------------------- */
#define MAXBITS  15
#define MAXLCODES 286
#define MAXDCODES 30

typedef struct { UINT16 count[MAXBITS + 1]; UINT16 sym[288]; } Huff;

typedef struct {
    const UINT8 *in, *end;
    UINT32 bits;
    int    nbits;
    bool   err;
    UINT8 *out;
    size_t olen, ocap;
    Huff   lit, dist, cl;
} Inflate;

static UINT32 getbits(Inflate *s, int n)
{
    while (s->nbits < n) {
        if (s->in >= s->end) { s->err = true; return 0; }
        s->bits |= (UINT32)*s->in++ << s->nbits;
        s->nbits += 8;
    }
    UINT32 v = s->bits & ((1u << n) - 1);
    s->bits >>= n;
    s->nbits -= n;
    return v;
}

/* Build canonical Huffman tables from code lengths; false if the lengths
 * are over-subscribed (an incomplete code is allowed, as in zlib). */
static bool build(Huff *h, const UINT8 *len, int n)
{
    UINT16 offs[MAXBITS + 1];
    memset(h->count, 0, sizeof(h->count));
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    if (h->count[0] == n) return true;          /* no codes: ok, fails on use */
    int left = 1;
    for (int l = 1; l <= MAXBITS; l++) {
        left <<= 1;
        left -= h->count[l];
        if (left < 0) return false;
    }
    offs[1] = 0;
    for (int l = 1; l < MAXBITS; l++) offs[l + 1] = offs[l] + h->count[l];
    for (int i = 0; i < n; i++)
        if (len[i]) h->sym[offs[len[i]]++] = (UINT16)i;
    return true;
}

static int decode(Inflate *s, const Huff *h)
{
    int code = 0, first = 0, index = 0;
    for (int l = 1; l <= MAXBITS; l++) {
        code |= (int)getbits(s, 1);
        if (s->err) return -1;
        int count = h->count[l];
        if (code - count < first) return h->sym[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static const UINT16 lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                  35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const UINT8  lext[29]  = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                  3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const UINT16 dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                  257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                  8193, 12289, 16385, 24577 };
static const UINT8  dext[30]  = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                  7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static bool put(Inflate *s, UINT8 b)
{
    if (s->olen >= s->ocap) return false;
    s->out[s->olen++] = b;
    return true;
}

static bool codes(Inflate *s)
{
    for (;;) {
        int sym = decode(s, &s->lit);
        if (sym < 0) return false;
        if (sym < 256) {
            if (!put(s, (UINT8)sym)) return false;
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) return false;
            UINT32 len = lbase[sym] + getbits(s, lext[sym]);
            int ds = decode(s, &s->dist);
            if (ds < 0 || ds >= 30) return false;
            UINT32 dist = dbase[ds] + getbits(s, dext[ds]);
            if (s->err || dist > s->olen || s->olen + len > s->ocap) return false;
            for (UINT32 i = 0; i < len; i++, s->olen++)
                s->out[s->olen] = s->out[s->olen - dist];
        }
    }
}

static bool stored(Inflate *s)
{
    s->bits = 0;                                  /* to a byte boundary */
    s->nbits = 0;
    if (s->end - s->in < 4) return false;
    UINT32 len  = s->in[0] | (s->in[1] << 8);
    UINT32 nlen = s->in[2] | (s->in[3] << 8);
    s->in += 4;
    if (len != (~nlen & 0xFFFF) || (size_t)(s->end - s->in) < len) return false;
    if (s->olen + len > s->ocap) return false;
    memcpy(s->out + s->olen, s->in, len);
    s->olen += len;
    s->in += len;
    return true;
}

static bool fixed(Inflate *s)
{
    UINT8 len[288];
    int i = 0;
    for (; i < 144; i++) len[i] = 8;
    for (; i < 256; i++) len[i] = 9;
    for (; i < 280; i++) len[i] = 7;
    for (; i < 288; i++) len[i] = 8;
    build(&s->lit, len, 288);
    for (i = 0; i < 30; i++) len[i] = 5;
    build(&s->dist, len, 30);
    return codes(s);
}

static bool dynamic(Inflate *s)
{
    static const UINT8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    UINT8 len[MAXLCODES + MAXDCODES];
    int nlen = (int)getbits(s, 5) + 257, ndist = (int)getbits(s, 5) + 1, ncode = (int)getbits(s, 4) + 4;
    if (s->err || nlen > MAXLCODES || ndist > MAXDCODES) return false;
    int i = 0;
    for (; i < ncode; i++) len[order[i]] = (UINT8)getbits(s, 3);
    for (; i < 19; i++) len[order[i]] = 0;
    if (s->err || !build(&s->cl, len, 19)) return false;

    for (i = 0; i < nlen + ndist;) {
        int sym = decode(s, &s->cl);
        if (sym < 0) return false;
        if (sym < 16) { len[i++] = (UINT8)sym; continue; }
        UINT8 v = 0;
        int rep;
        if (sym == 16) {
            if (i == 0) return false;
            v = len[i - 1];
            rep = 3 + (int)getbits(s, 2);
        } else if (sym == 17) {
            rep = 3 + (int)getbits(s, 3);
        } else {
            rep = 11 + (int)getbits(s, 7);
        }
        if (s->err || i + rep > nlen + ndist) return false;
        while (rep--) len[i++] = v;
    }
    if (len[256] == 0) return false;              /* no end-of-block code */
    if (!build(&s->lit, len, nlen) || !build(&s->dist, len + nlen, ndist)) return false;
    return codes(s);
}

long ZlibInflate(const void *src, size_t len, void *dst, size_t cap)
{
    const UINT8 *p = src;
    if (len < 2 || (p[0] & 0x0F) != 8 || ((p[0] << 8) | p[1]) % 31 || (p[1] & 0x20))
        return -1;                                /* not deflate / preset dictionary */
    Inflate *s = kzalloc(sizeof(*s));
    if (!s) return -1;
    s->in = p + 2;
    s->end = p + len;
    s->out = dst;
    s->ocap = cap;
    bool ok = true;
    int last;
    do {
        last = (int)getbits(s, 1);
        int type = (int)getbits(s, 2);
        if (s->err) { ok = false; break; }
        if (type == 0)      ok = stored(s);
        else if (type == 1) ok = fixed(s);
        else if (type == 2) ok = dynamic(s);
        else                ok = false;
    } while (ok && !last);
    long n = ok && !s->err ? (long)s->olen : -1;
    kfree(s);
    return n;
}
