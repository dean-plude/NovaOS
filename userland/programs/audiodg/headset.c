/*
 * headset.c — a Bluetooth headset's audio: hands-free voice (HFP, with
 * its microphone) and stereo (A2DP), as Windows' BthHFAud and BthA2dp
 * drivers give a headset's (audiodg.h)
 *
 * When a paired headset's Hands-Free (0x111E) or Audio Sink (0x110B)
 * service is switched on (bthprops.cpl's BluetoothSetServiceState), the
 * kernel lists it (novasound.h's SOUND_HEADSETS).  This connects them over
 * the links that the kernel opens and, while they are connected, the mixer
 * has the headset as Windows lists it:
 *
 *   - "Headphones (NAME)": A2DP's stereo, the default output once it is
 *     there.  AVDTP (Bluetooth's Audio/Video Distribution Transport
 *     Protocol 1.3) on L2CAP PSM 0x19: discover the headset's stream end
 *     points, read the sink's SBC capabilities, configure it (48 kHz, else
 *     44.1 kHz; joint stereo; 16 blocks, 8 subbands; loudness; bitpool up
 *     to 53, as Windows uses), open its media channel, then start the
 *     stream while something plays and suspend it after two seconds of
 *     silence.  The output's ring is taken at the stream's rate, encoded
 *     by sbc.c and sent in RTP packets of as many frames as the channel's
 *     MTU holds;
 *   - "Headset (NAME Hands-Free)", an output and a microphone: HFP 1.8's
 *     audio gateway (the computer's side).  RFCOMM (TS 07.10 as Bluetooth's
 *     RFCOMM 1.2 uses it: multiplexer start-up, parameter negotiation with
 *     credit-based flow control, modem status) on L2CAP PSM 3 to the
 *     headset's Hands-Free channel (from its SDP record), on which the
 *     headset sets up the service level connection with AT commands (its
 *     features, the indicators, event reporting) that this answers as a
 *     gateway with no telephone does.  Voice goes on a synchronous link
 *     (HEADSET_VOICE: eSCO or SCO, CVSD, 8 kHz 16-bit samples),
 *     opened while the output plays or the microphone records and closed
 *     after two seconds of neither.
 *
 * A thread a headset runs everything: connecting, then every 10 ms taking
 * what the outputs' rings hold (their positions move at their rates, so
 * the mixer stays ahead of them as of a sound card) and sending it, and
 * hearing what the headset sends, the microphone's samples among it.  When
 * the headset goes (its link drops, a channel closes) its devices leave the
 * mixer and it is tried again every 10 seconds.
 *
 * Not done: wideband speech (mSBC), AAC and other codecs, absolute volume
 * (AVRCP), remote control buttons, the headset connecting to us.
 */
#include "audiodg.h"
#include "sbc.h"

#define TICK_MS      10
#define RETRY_MS     10000
#define IDLE_MS      2000              /* silence before the stream or voice link is let go */
#define A2DP_FRAMES  8192              /* the stereo output's ring: frames */
#define HF_RATE      8000
#define HF_FRAMES    2048              /* the hands-free output's ring (stereo) and the microphone's (mono) */
#define SCO_CHUNK    24                /* samples sent on the voice link at a time (48 bytes) */
#define MAX_PKT      1024              /* a media packet */
#define MOST_DUE(rate) ((rate) * 3 * TICK_MS / 1000)   /* frames taken from an output at once */
#define BITPOOL_FLOOR 16               /* the lowest bitpool a congested stream drops to */
#define PSM_RFCOMM   0x0003
#define PSM_AVDTP    0x0019

/* RFCOMM frame types (the control field without its P/F bit) */
#define RF_SABM 0x2F
#define RF_UA   0x63
#define RF_DM   0x0F
#define RF_DISC 0x43
#define RF_UIH  0xEF
#define RF_PF   0x10
/* multiplexer commands' type octets (type << 2 | C/R << 1 | EA) */
#define MUX_PN  0x80
#define MUX_MSC 0xE0
#define MUX_NSC 0x10
#define CREDITS 7                      /* given to the headset at a time */

/* AVDTP signals */
#define AV_DISCOVER   0x01
#define AV_GET_CAPS   0x02
#define AV_SET_CONFIG 0x03
#define AV_OPEN       0x06
#define AV_START      0x07
#define AV_CLOSE      0x08
#define AV_SUSPEND    0x09
#define AV_ABORT      0x0A
#define AV_GET_ALL    0x0C
#define AV_DELAY      0x0D

/* One of the mixer's devices: a ring of @frames frames, of which the thread
 * here has done @at and the mixer, for an input, @read.  Under @lock. */
typedef struct {
    unsigned id, rate, channels, frames;
    bool     on;                       /* the mixer has it */
    SRWLOCK  lock;
    short   *ring;
    unsigned long long at, read;
    NovaSoundName n;
} Port;

enum { HF_OUT, HF_IN, A2DP_OUT, PORTS };       /* (in the order they come: the last output is the default, Windows'
                                                * choice too: voice is the communications device) */

typedef struct {
    NovaHeadset about;                 /* (id 0: free) */
    HANDLE    thread;
    volatile LONG kick, gone;          /* it connected to us: try now; its services are off */
    unsigned  open;                    /* the links that are (NovaHeadsetAsk) */
    unsigned  mtu;                     /* the media channel's */
    /* RFCOMM and the hands-free service level connection */
    UINT8     dlci;
    int       mux_ua, dlc_ua, pn;      /* 0 waiting, 1 yes, -1 refused */
    bool      cfc;                     /* credit-based flow control */
    int       tx_credits, rx_credits;  /* (the headset's: given and not used yet) */
    UINT32    frame;                   /* the DLC's frame size */
    char      at[256];                 /* AT commands from the headset, not yet answered */
    UINT32    at_len;
    bool      slc, hfp_up;
    /* A2DP */
    UINT8     label, acp;
    UINT32    want;                    /* (label << 8 | signal) of the command waiting for its answer */
    int       got;                     /* its message type (2 accept, 3 reject), 0 none yet */
    UINT8     resp[256];
    UINT32    resp_len;
    SbcEncoder sbc;
    bool      streaming, a2dp_up;
    UINT16    seq;
    UINT32    ts;
    /* the mixer's devices */
    Port      port[PORTS];
    volatile LONG rec;                 /* the microphone records */
    UINT64    t0, adone, hdone;        /* when the devices came, frames due of each output since */
    UINT64    a_heard, h_heard;        /* when something last played */
    UINT64    a_since, a_frames;       /* the stream: when it started, the frames sent */
    UINT64    t_enc, t_send;           /* (100 ns spent encoding, sending) */
    UINT8     bp_min, bp_max, bp_low;  /* the bitpools configured, and the stream's lowest */
    UINT64    bp_when;                 /* when the bitpool last changed */
    INT16     pend[2 * 128];           /* stereo frames for the next SBC frame */
    UINT32    npend;
    UINT8     pkt[MAX_PKT];            /* the media packet being filled */
    UINT32    pkt_len, pkt_frames;
    INT16     voice[SCO_CHUNK];
    UINT32    nvoice;
    UINT8     in[NOVASOUND_PACKET];
} Headset;

static Headset g_headset[NOVASOUND_HEADSETS];
static unsigned g_ids = HEADSET_DEVICES;

static UINT64 now_100ns(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (UINT64)(c.QuadPart / f.QuadPart) * 10000000 + (UINT64)(c.QuadPart % f.QuadPart) * 10000000 / (UINT64)f.QuadPart;
}

static UINT64 now_ms(void) { return now_100ns() / 10000; }

/* -----------------------------------------------------------------------
 * The kernel's links to it
 * ----------------------------------------------------------------------- */
static bool ask(Headset *a, NovaHeadsetAsk *q)
{
    q->id = a->about.id;
    bool ok = !NtNovaAudioCtl(g_cards, SOUND_HEADSET, 0, q);
    a->open = q->open;
    return ok;
}

static bool is_open(const Headset *a, unsigned link) { return a->open >> link & 1; }

/* How much a packet on it may carry; 0: it did not open */
static unsigned open_link(Headset *a, unsigned link, unsigned psm)
{
    NovaHeadsetAsk q = { .op = HEADSET_OPEN, .link = link, .value = psm };
    return ask(a, &q) ? link == HEADSET_VOICE ? SCO_CHUNK * 2 : q.size : 0;
}

static void close_link(Headset *a, unsigned link)
{
    NovaHeadsetAsk q = { .op = HEADSET_CLOSE, .link = link };
    ask(a, &q);
}

static bool send(Headset *a, unsigned link, const void *p, unsigned n)
{
    NovaHeadsetAsk q = { .op = HEADSET_SEND, .link = link, .size = n, .buffer = (ULONG_PTR)p };
    return ask(a, &q);
}

static void rf_rx(Headset *a, const UINT8 *p, UINT32 n);
static void av_rx(Headset *a, const UINT8 *p, UINT32 n);
static void sco_rx(Headset *a, const UINT8 *p, UINT32 n);

/* What it sent next, waiting @ms at most: false if nothing came */
static bool hear(Headset *a, unsigned ms)
{
    NovaHeadsetAsk q = { .op = HEADSET_RECEIVE, .value = ms, .buffer = (ULONG_PTR)a->in };
    if (!ask(a, &q)) { a->open = 0; Sleep(ms); return false; }
    if (q.link == HEADSET_RFCOMM) rf_rx(a, a->in, q.size);
    else if (q.link == HEADSET_SIGNAL) av_rx(a, a->in, q.size);
    else if (q.link == HEADSET_VOICE) sco_rx(a, a->in, q.size);
    return q.link < HEADSET_LINKS;
}

/* Hear it until @cond, at most @ms, while the headset is wanted */
#define WAIT(a, cond, ms) ({ UINT64 _end = now_ms() + (ms); while (!(cond) && now_ms() < _end && !(a)->gone) hear(a, 10); (bool)(cond); })

/* ---- RFCOMM ---- */

static UINT8 g_crc[256];

static void crc_init(void)
{
    for (int i = 0; i < 256; i++) {
        UINT8 c = (UINT8)i;
        for (int k = 0; k < 8; k++) c = c & 1 ? (UINT8)((c >> 1) ^ 0xE0) : (UINT8)(c >> 1);
        g_crc[i] = c;
    }
}

static UINT8 fcs(const UINT8 *p, int n)
{
    UINT8 f = 0xFF;
    for (int i = 0; i < n; i++) f = g_crc[f ^ p[i]];
    return (UINT8)(0xFF - f);
}

/* A frame on DLCI @dlci: @ctl (P/F included), @info; @credits (>= 0): a
 * credit octet first (UIH with P set).  We started the session, so our
 * commands and data carry C/R 1 and our responses 0. */
static bool rf_send(Headset *a, UINT8 dlci, UINT8 ctl, bool cmd, int credits, const UINT8 *info, UINT32 n)
{
    UINT8 f[8 + 256];
    if (n > 250) return false;
    UINT32 k = 0;
    f[k++] = (UINT8)(dlci << 2 | (cmd ? 2 : 0) | 1);
    f[k++] = credits >= 0 ? (UINT8)(ctl | RF_PF) : ctl;
    if (n < 128) f[k++] = (UINT8)(n << 1 | 1);
    else { f[k++] = (UINT8)(n << 1); f[k++] = (UINT8)(n >> 7); }
    if (credits >= 0) f[k++] = (UINT8)credits;
    memcpy(f + k, info, n);
    k += n;
    f[k] = fcs(f, (ctl & ~RF_PF) == RF_UIH ? 2 : 3);
    return send(a, HEADSET_RFCOMM, f, k + 1);
}

static bool rf_mux(Headset *a, UINT8 type, bool cmd, const UINT8 *v, UINT8 n)
{
    UINT8 b[16];
    b[0] = (UINT8)(type | (cmd ? 2 : 0) | 1);
    b[1] = (UINT8)(n << 1 | 1);
    memcpy(b + 2, v, n);
    return rf_send(a, 0, RF_UIH, true, -1, b, 2u + n);
}

/* A multiplexer command or response from the headset (on DLCI 0) */
static void rf_mux_in(Headset *a, const UINT8 *p, UINT32 n)
{
    if (n < 2) return;
    UINT8 type = p[0] & 0xFC;
    bool cmd = p[0] & 2;
    UINT32 len = p[1] >> 1;
    const UINT8 *v = p + 2;
    if (2 + len > n) return;
    if (type == MUX_PN && len >= 8) {
        if (cmd) {                                              /* (its own: taken as it asks) */
            UINT8 r[8];
            memcpy(r, v, 8);
            if ((r[1] & 0xF0) == 0xF0) r[1] = (UINT8)((r[1] & 0x0F) | 0xE0);
            rf_mux(a, MUX_PN, false, r, 8);
        } else if ((v[0] & 0x3F) == a->dlci) {
            a->cfc = (v[1] & 0xF0) == 0xE0;
            a->tx_credits = a->cfc ? (v[7] & 7) : 0;
            UINT32 fs = (UINT32)(v[4] | v[5] << 8);
            if (fs && fs < a->frame) a->frame = fs;
            a->pn = 1;
        }
    } else if (type == MUX_MSC && len >= 2) {
        if (cmd) rf_mux(a, MUX_MSC, false, v, (UINT8)len);      /* (its modem status: acknowledged) */
    } else if (cmd) {                                           /* anything else: not supported */
        UINT8 t = p[0];
        rf_mux(a, MUX_NSC, false, &t, 1);
    }
}

/* A frame from the headset's RFCOMM */
static void rf_rx(Headset *a, const UINT8 *p, UINT32 n)
{
    if (n < 4) return;
    UINT8 dlci = p[0] >> 2, ctl = p[1] & (UINT8)~RF_PF;
    bool pf = p[1] & RF_PF;
    UINT32 k = 2, len = p[2] >> 1;
    if (!(p[2] & 1)) { if (n < 5) return; len |= (UINT32)p[3] << 7; k++; }
    k++;
    switch (ctl) {
    case RF_UA:
        if (dlci == 0) a->mux_ua = 1;
        else if (dlci == a->dlci) a->dlc_ua = 1;
        break;
    case RF_DM:
        if (dlci == 0) a->mux_ua = -1;
        else if (dlci == a->dlci) { a->dlc_ua = -1; a->hfp_up = false; }
        break;
    case RF_DISC:
        rf_send(a, dlci, RF_UA | RF_PF, false, -1, NULL, 0);
        if (dlci == 0 || dlci == a->dlci) { a->dlc_ua = -1; a->hfp_up = false; }
        break;
    case RF_SABM:                                               /* (a channel of its own: none here) */
        rf_send(a, dlci, RF_DM | RF_PF, false, -1, NULL, 0);
        break;
    case RF_UIH:
        if (pf && a->cfc && dlci) {                             /* credits for us */
            if (k >= n) return;
            a->tx_credits += p[k++];
        }
        if (k + len > n) return;
        if (dlci == 0) { rf_mux_in(a, p + k, len); break; }
        if (dlci != a->dlci || !len) break;
        if (a->cfc) a->rx_credits--;
        for (UINT32 i = 0; i < len && a->at_len < sizeof(a->at); i++) a->at[a->at_len++] = (char)p[k + i];
        break;
    }
}

/* Text on the hands-free DLC (as many frames as it takes, each when there
 * is a credit for it) */
static bool rf_write(Headset *a, const char *s)
{
    UINT32 n = (UINT32)strlen(s);
    for (UINT32 off = 0; off < n; ) {
        UINT32 k = n - off < a->frame ? n - off : a->frame;
        if (a->cfc && !WAIT(a, a->tx_credits > 0 || !a->hfp_up, 2000)) return false;
        if (a->cfc) a->tx_credits--;
        int give = -1;
        if (a->cfc && a->rx_credits <= CREDITS / 2) { give = CREDITS - a->rx_credits; a->rx_credits = CREDITS; }
        if (!rf_send(a, a->dlci, RF_UIH, true, give, (const UINT8 *)s + off, k)) return false;
        off += k;
    }
    return true;
}

static void reply(Headset *a, const char *text)
{
    char b[300];
    snprintf(b, sizeof(b), "\r\n%s\r\n", text);
    rf_write(a, b);
}

/* One AT command from the headset, answered as an audio gateway with no
 * telephone: its features, the indicators (service, no call, full signal,
 * not roaming, battery full) and event reporting set up the service level
 * connection; the rest are taken or refused */
static void at_command(Headset *a, const char *c)
{
    static const char *const ok[] = { "AT+BAC=", "AT+VGS=", "AT+VGM=", "AT+CLIP=", "AT+CCWA=", "AT+NREC=", "AT+CMEE=",
                                      "AT+BIA=", "AT+XAPL=", "AT+IPHONEACCEV=", "AT+COPS=", "AT+CLCC", "AT+BTRH?", "AT+CNUM",
                                      "AT+XEVENT=", "AT+BCC" };
    if (!strncmp(c, "AT+BRSF=", 8)) {
        reply(a, "+BRSF: 0");
    } else if (!strcmp(c, "AT+CIND=?")) {
        reply(a, "+CIND: (\"service\",(0,1)),(\"call\",(0,1)),(\"callsetup\",(0-3)),(\"callheld\",(0-2)),"
                 "(\"signal\",(0-5)),(\"roam\",(0,1)),(\"battchg\",(0-5))");
    } else if (!strcmp(c, "AT+CIND?")) {
        reply(a, "+CIND: 1,0,0,0,5,0,5");
    } else if (!strncmp(c, "AT+CMER=", 8)) {
        reply(a, "OK");
        if (!a->slc) Say("[BTHAUD] %s: Hands-Free service level connection up", a->about.name);
        a->slc = true;
        return;
    } else if (!strcmp(c, "AT+CHLD=?")) {
        reply(a, "+CHLD: (0,1,2,3)");
    } else if (!strcmp(c, "AT+COPS?")) {
        reply(a, "+COPS: 0,0,\"NovaOS\"");
    } else {
        bool known = false;
        for (UINT32 i = 0; i < sizeof(ok) / sizeof(ok[0]) && !known; i++) known = !strncmp(c, ok[i], strlen(ok[i]));
        reply(a, known ? "OK" : "ERROR");
        return;
    }
    reply(a, "OK");
}

/* The AT commands that came, each answered; and credits given back */
static void hfp_poll(Headset *a)
{
    for (;;) {
        char line[256];
        int n = -1;
        for (UINT32 i = 0; i < a->at_len; i++)
            if (a->at[i] == '\r') {
                UINT32 s = 0;
                while (s < i && (a->at[s] == '\n' || a->at[s] == ' ')) s++;
                n = (int)(i - s);
                memcpy(line, a->at + s, (UINT32)n);
                line[n] = 0;
                a->at_len -= i + 1;
                memmove(a->at, a->at + i + 1, a->at_len);
                break;
            }
        if (n < 0 && a->at_len == sizeof(a->at)) a->at_len = 0;   /* (no end in sight: dropped) */
        if (n < 0) break;
        if (n) at_command(a, line);
    }
    if (a->cfc && a->hfp_up && a->rx_credits <= CREDITS / 2) {
        int give = CREDITS - a->rx_credits;
        a->rx_credits = CREDITS;
        rf_send(a, a->dlci, RF_UIH, true, give, NULL, 0);
    }
}

/* RFCOMM to the headset's Hands-Free channel, then its service level connection */
static bool hfp_connect(Headset *a)
{
    a->dlci = (UINT8)(a->about.channel << 1);                            /* (the server's channel, direction 0: we started it) */
    a->mux_ua = a->dlc_ua = a->pn = 0;
    a->slc = a->hfp_up = a->cfc = false;
    a->tx_credits = a->rx_credits = 0;
    a->at_len = 0;
    UINT32 mtu = open_link(a, HEADSET_RFCOMM, PSM_RFCOMM);
    if (!mtu) return false;
    a->frame = mtu > 132 ? 127 : mtu - 5;
    rf_send(a, 0, RF_SABM | RF_PF, true, -1, NULL, 0);
    if (!WAIT(a, a->mux_ua, 5000) || a->mux_ua < 0) { Say("[BTHAUD] %s: RFCOMM refused", a->about.name); return false; }
    UINT8 pn[8] = { a->dlci, 0xF0, 7, 0, (UINT8)a->frame, (UINT8)(a->frame >> 8), 0, CREDITS };
    a->rx_credits = CREDITS;
    rf_mux(a, MUX_PN, true, pn, 8);
    if (!WAIT(a, a->pn, 3000)) a->rx_credits = 0;               /* (no answer: no flow control) */
    rf_send(a, a->dlci, RF_SABM | RF_PF, true, -1, NULL, 0);
    if (!WAIT(a, a->dlc_ua, 5000) || a->dlc_ua < 0) {
        Say("[BTHAUD] %s: RFCOMM channel %u refused", a->about.name, a->about.channel);
        return false;
    }
    a->hfp_up = true;
    UINT8 msc[2] = { (UINT8)(a->dlci << 2 | 3), 0x8D };          /* (ready: RTC, RTR, DV) */
    rf_mux(a, MUX_MSC, true, msc, 2);
    for (UINT64 end = now_ms() + 10000; !a->slc && a->hfp_up && !a->gone && now_ms() < end; hear(a, 10)) hfp_poll(a);
    if (!a->slc) { Say("[BTHAUD] %s: no Hands-Free service level connection", a->about.name); return false; }
    Say("[BTHAUD] %s: Hands-Free on RFCOMM channel %u (%s)", a->about.name, a->about.channel,
            a->cfc ? "credit-based flow control" : "no flow control");
    return true;
}

/* ---- AVDTP ---- */

static void av_send(Headset *a, UINT8 label, UINT8 type, UINT8 sig, const UINT8 *p, UINT32 n)
{
    UINT8 b[64];
    if (n > sizeof(b) - 2) return;
    b[0] = (UINT8)(label << 4 | type);
    b[1] = sig;
    memcpy(b + 2, p, n);
    send(a, HEADSET_SIGNAL, b, 2 + n);
}

/* Our own stream end point (SEID 1, an SBC source), for a headset that asks */
static UINT32 our_caps(UINT8 *o)
{
    static const UINT8 caps[] = { 0x01, 0x00, 0x07, 0x06, 0x00, 0x00, 0x30, 0xFF, 0x02, 53 };
    memcpy(o, caps, sizeof(caps));
    return sizeof(caps);
}

/* A signalling message from the headset */
static void av_rx(Headset *a, const UINT8 *p, UINT32 n)
{
    if (n < 2) return;
    UINT8 label = p[0] >> 4, type = p[0] & 3, sig = p[1] & 0x3F;
    if ((p[0] >> 2 & 3) != 0) return;                           /* (fragmented messages: none expected) */
    if (type == 0) {                                            /* its command */
        UINT8 b[32];
        switch (sig) {
        case AV_DISCOVER:
            b[0] = 1 << 2;
            b[1] = 0 << 4 | 0 << 3;                             /* (audio, source) */
            av_send(a, label, 2, sig, b, 2);
            return;
        case AV_GET_CAPS:
        case AV_GET_ALL:
            av_send(a, label, 2, sig, b, our_caps(b));
            return;
        case AV_SUSPEND:
            a->streaming = false;
            av_send(a, label, 2, sig, NULL, 0);
            return;
        case AV_CLOSE:
        case AV_ABORT:
            a->streaming = false;
            a->a2dp_up = false;
            av_send(a, label, 2, sig, NULL, 0);
            return;
        case AV_DELAY:
        case AV_START:
            av_send(a, label, 2, sig, NULL, 0);
            return;
        }
        av_send(a, label, 1, sig, NULL, 0);                     /* (general reject) */
        return;
    }
    if (a->want == ((UINT32)label << 8 | sig) && !a->got) {
        UINT32 k = n - 2 < sizeof(a->resp) ? n - 2 : sizeof(a->resp);
        memcpy(a->resp, p + 2, k);
        a->resp_len = k;
        a->got = type;
    }
}

/* Command @sig, waiting for its answer: true if accepted (its parameters in a->resp) */
static bool av_cmd(Headset *a, UINT8 sig, const UINT8 *p, UINT32 n)
{
    a->label = (UINT8)((a->label + 1) & 15);
    a->got = 0;
    a->resp_len = 0;
    a->want = (UINT32)a->label << 8 | sig;
    av_send(a, a->label, 0, sig, p, n);
    bool ok = WAIT(a, a->got, 3000) && a->got == 2;
    a->want = 0;
    if (!ok) Say("[BTHAUD] %s: AVDTP signal %u %s", a->about.name, sig, a->got ? "rejected" : "not answered");
    return ok;
}

static const char *const g_modes[] = { "mono", "dual channel", "stereo", "joint stereo" };

/* The headset's SBC sink: found, configured, opened */
static bool a2dp_connect(Headset *a)
{
    a->streaming = a->a2dp_up = false;
    if (!open_link(a, HEADSET_SIGNAL, PSM_AVDTP) || !av_cmd(a, AV_DISCOVER, NULL, 0)) return false;
    UINT8 seps[32];
    UINT32 nseps = a->resp_len / 2 < 16 ? a->resp_len / 2 : 16;
    memcpy(seps, a->resp, nseps * 2);
    for (UINT32 i = 0; i < nseps; i++) {
        UINT8 seid = seps[2 * i] >> 2;
        if ((seps[2 * i] & 2) || (seps[2 * i + 1] >> 4) != 0 || !(seps[2 * i + 1] & 8)) continue;   /* (in use, not audio, a source) */
        UINT8 q = (UINT8)(seid << 2);
        if (!av_cmd(a, AV_GET_CAPS, &q, 1)) continue;
        const UINT8 *c = NULL;
        for (UINT32 o = 0; o + 2 <= a->resp_len && o + 2 + a->resp[o + 1] <= a->resp_len; o += 2u + a->resp[o + 1])
            if (a->resp[o] == 0x07 && a->resp[o + 1] >= 6 && a->resp[o + 2] >> 4 == 0 && a->resp[o + 3] == 0) c = a->resp + o + 4;
        if (!c) continue;                                       /* (no SBC) */
        SbcEncoder *e = &a->sbc;
        memset(e, 0, sizeof(*e));
        e->rate = c[0] & 0x10 ? 48000 : c[0] & 0x20 ? 44100 : 0;
        e->mode = c[0] & 0x01 ? SBC_JOINT : c[0] & 0x02 ? SBC_STEREO : c[0] & 0x08 ? SBC_MONO : 0xFF;
        e->blocks = c[1] & 0x10 ? 16 : c[1] & 0x20 ? 12 : c[1] & 0x40 ? 8 : 4;
        e->subbands = c[1] & 0x04 ? 8 : 0;
        e->snr = c[1] & 0x01 ? 0 : 1;
        e->bitpool = c[3] < 53 ? c[3] : 53;
        a->bp_max = e->bitpool;
        a->bp_min = c[2] > BITPOOL_FLOOR ? c[2] : BITPOOL_FLOOR;
        if (a->bp_min > a->bp_max) a->bp_min = a->bp_max;
        if (e->bitpool < c[2] || e->mode == 0xFF || !SbcInit(e)) {
            Say("[BTHAUD] %s: SEID %u: no SBC this source can make (%02x %02x %u-%u)", a->about.name, seid, c[0], c[1], c[2], c[3]);
            continue;
        }
        UINT8 cfg[12] = { (UINT8)(seid << 2), 1 << 2, 0x01, 0x00, 0x07, 0x06, 0x00, 0x00,
                          (UINT8)((e->rate == 48000 ? 0x10 : 0x20) | (e->mode == SBC_JOINT ? 0x01 : e->mode == SBC_STEREO ? 0x02 : 0x08)),
                          (UINT8)((e->blocks == 16 ? 0x10 : e->blocks == 12 ? 0x20 : e->blocks == 8 ? 0x40 : 0x80) | 0x04 |
                                  (e->snr ? 0x02 : 0x01)), a->bp_min, e->bitpool };
        if (!av_cmd(a, AV_SET_CONFIG, cfg, sizeof(cfg)) || !av_cmd(a, AV_OPEN, &q, 1)) return false;
        a->mtu = open_link(a, HEADSET_MEDIA, PSM_AVDTP);
        if (!a->mtu) return false;
        a->acp = seid;
        a->a2dp_up = true;
        Say("[BTHAUD] %s: A2DP sink SEID %u: SBC %u.%u kHz %s, %u blocks, 8 subbands, %s, bitpool %u, %u-byte frames",
                a->about.name, seid, e->rate / 1000, e->rate % 1000 / 100, g_modes[e->mode], e->blocks, e->snr ? "SNR" : "loudness",
                e->bitpool, SbcFrameLength(e));
        return true;
    }
    Say("[BTHAUD] %s: no SBC audio sink", a->about.name);
    return false;
}

/* The media packet so far, sent (RTP, then SBC's header: its frame count) */
static void a2dp_flush(Headset *a)
{
    if (!a->pkt_frames) return;
    UINT8 *p = a->pkt;
    p[0] = 0x80;                                                /* (RTP version 2) */
    p[1] = 0x60;                                                /* (payload type 96) */
    p[2] = (UINT8)(a->seq >> 8); p[3] = (UINT8)a->seq;
    p[4] = (UINT8)(a->ts >> 24); p[5] = (UINT8)(a->ts >> 16); p[6] = (UINT8)(a->ts >> 8); p[7] = (UINT8)a->ts;
    p[8] = p[9] = p[10] = 0; p[11] = 1;                         /* (SSRC) */
    p[12] = (UINT8)a->pkt_frames;
    UINT64 t = now_100ns();
    send(a, HEADSET_MEDIA, p, a->pkt_len);
    a->t_send += now_100ns() - t;
    a->seq++;
    a->ts += a->pkt_frames * SbcFrameSamples(&a->sbc);
    a->pkt_len = 13;
    a->pkt_frames = 0;
}

static void a2dp_frame(Headset *a)
{
    UINT32 len = SbcFrameLength(&a->sbc), mtu = min(a->mtu, MAX_PKT);
    if (a->pkt_len + len > mtu || a->pkt_frames == 15) a2dp_flush(a);
    UINT64 t = now_100ns();
    SbcEncode(&a->sbc, a->pend, a->pkt + a->pkt_len);
    a->t_enc += now_100ns() - t;
    a->pkt_len += len;
    a->pkt_frames++;
}

/* ---- the mixer's devices ---- */

/* The microphone's samples, from the voice link */
static void sco_rx(Headset *a, const UINT8 *data, UINT32 len)
{
    Port *p = &a->port[HF_IN];
    AcquireSRWLockExclusive(&p->lock);
    for (UINT32 i = 0; i + 1 < len; i += 2) p->ring[p->at++ % p->frames] = (short)(data[i] | data[i + 1] << 8);
    ReleaseSRWLockExclusive(&p->lock);
}

/* The next @n frames of output @p into @to, silence left behind them: true
 * if there is a sound in them */
static bool played(Port *p, short *to, UINT32 n)
{
    bool sound = false;
    AcquireSRWLockExclusive(&p->lock);
    for (UINT32 i = 0; i < n; i++, p->at++) {
        short *f = p->ring + p->at % p->frames * 2;
        sound |= f[0] || f[1];
        to[2 * i] = f[0];
        to[2 * i + 1] = f[1];
        f[0] = f[1] = 0;
    }
    ReleaseSRWLockExclusive(&p->lock);
    return sound;
}

static void attach(Headset *a)
{
    a->t0 = now_ms();
    a->adone = a->hdone = 0;
    a->npend = a->nvoice = 0;
    a->pkt_len = 13;
    a->pkt_frames = 0;
    a->a_heard = a->h_heard = 0;
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < PORTS; i++) {
        Port *p = &a->port[i];
        memset(p->ring, 0, p->frames * p->channels * sizeof(short));
        p->at = p->read = 0;
        p->id = ++g_ids;
        p->on = i == A2DP_OUT ? a->a2dp_up : a->hfp_up;
    }
    a->port[A2DP_OUT].rate = a->sbc.rate ? a->sbc.rate : 48000;
    ReleaseSRWLockExclusive(&g_lock);
}

static void detach(Headset *a)
{
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < PORTS; i++) a->port[i].on = false;
    a->rec = 0;
    ReleaseSRWLockExclusive(&g_lock);
}

/* The frames an output's device has played by now (its rate since the
 * devices came): how many to take from its ring this time.  A thread held
 * up catches up three ticks at a time, never more: the mixer fills the
 * ring only 80 ms ahead of the position, and taking a long wait's worth
 * at once would read past it into silence.  Held up for over 250 ms, what
 * fell behind is dropped. */
static UINT32 due(Headset *a, UINT64 now, UINT32 rate, UINT64 *done)
{
    UINT64 want = (now - a->t0) * rate / 1000, most = MOST_DUE(rate);
    if (want - *done > rate / 4) *done = want - rate / 50;
    UINT64 n = want - *done;
    if (n > most) n = most;
    *done += n;
    return (UINT32)n;
}

/* The bitpool to the link: while sending falls behind (the radio's link
 * or its USB transfers too slow for the stream), fewer bits a frame, down
 * to the lowest the headset was configured with; back up once it keeps up
 * (as Android's and BlueZ's sources adapt theirs).  Each frame's header
 * carries its bitpool, so the headset follows. */
static void a2dp_adapt(Headset *a, UINT64 now)
{
    UINT32 rate = a->sbc.rate;
    UINT64 lag = (now - a->t0) * rate / 1000 - a->adone;
    UINT8 bp = a->sbc.bitpool;
    if (lag > rate / 25 && now - a->bp_when >= 100 && bp > a->bp_min)            /* 40 ms behind */
        bp = bp - 6 > a->bp_min ? bp - 6 : a->bp_min;
    else if (lag < rate / 100 && now - a->bp_when >= 2000 && bp < a->bp_max)      /* keeping up for 2 s */
        bp = bp + 2 < a->bp_max ? bp + 2 : a->bp_max;
    if (bp == a->sbc.bitpool) return;
    a2dp_flush(a);
    a->sbc.bitpool = bp;
    a->bp_when = now;
    if (bp < a->bp_low) a->bp_low = bp;
}

static void a2dp_pump(Headset *a, UINT64 now)
{
    short f[2 * MOST_DUE(48000)];
    UINT32 n = due(a, now, a->sbc.rate, &a->adone);
    bool sound = played(&a->port[A2DP_OUT], f, n);
    for (UINT32 i = 0; i < n && a->streaming; i++) {
        a->a_frames++;
        a->pend[2 * a->npend] = f[2 * i];
        a->pend[2 * a->npend + 1] = f[2 * i + 1];
        if (++a->npend == SbcFrameSamples(&a->sbc)) { a2dp_frame(a); a->npend = 0; }
    }
    if (a->streaming) a2dp_adapt(a, now);
    if (sound) a->a_heard = now;
    UINT8 q = (UINT8)(a->acp << 2);
    if (sound && !a->streaming) {
        if (av_cmd(a, AV_START, &q, 1)) {
            a->streaming = true;
            a->npend = 0;
            a->a_since = now_ms();
            a->a_frames = a->t_enc = a->t_send = 0;
            a->bp_low = a->sbc.bitpool;
            Say("[BTHAUD] %s: A2DP stream started", a->about.name);
        }
    } else if (!sound && a->streaming && now - a->a_heard > IDLE_MS) {
        a->streaming = false;
        if (av_cmd(a, AV_SUSPEND, &q, 1))
            Say("[BTHAUD] %s: A2DP stream suspended (%u packets; %u ms of sound in %u ms, %u ms of it encoding and %u "
                    "sending; bitpool %u, %u at the lowest)", a->about.name, a->seq, (UINT32)(a->a_frames * 1000 / a->sbc.rate),
                    (UINT32)(now_ms() - a->a_since), (UINT32)(a->t_enc / 10000), (UINT32)(a->t_send / 10000),
                    a->sbc.bitpool, a->bp_low);
    }
}

static void hfp_pump(Headset *a, UINT64 now)
{
    hfp_poll(a);
    short f[2 * MOST_DUE(HF_RATE)];
    UINT32 n = due(a, now, HF_RATE, &a->hdone);
    bool sound = played(&a->port[HF_OUT], f, n), up = is_open(a, HEADSET_VOICE);
    for (UINT32 i = 0; i < n && up; i++) {
        a->voice[a->nvoice++] = (INT16)((f[2 * i] + f[2 * i + 1]) / 2);
        if (a->nvoice == SCO_CHUNK) { send(a, HEADSET_VOICE, a->voice, sizeof(a->voice)); a->nvoice = 0; }
    }
    if (sound) a->h_heard = now;
    if ((sound || a->rec) && !up) {
        if (open_link(a, HEADSET_VOICE, 0)) {
            a->nvoice = 0;
            Say("[BTHAUD] %s: voice link open (%s)", a->about.name, a->rec ? "recording" : "playing");
        }
        a->hdone = (now_ms() - a->t0) * HF_RATE / 1000;          /* (what played while it opened: gone) */
    } else if (up && !sound && !a->rec && now - a->h_heard > IDLE_MS) {
        close_link(a, HEADSET_VOICE);
        Say("[BTHAUD] %s: voice link closed", a->about.name);
    }
}

/* ---- the headset's thread ---- */

static void links_close(Headset *a)
{
    if (is_open(a, HEADSET_RFCOMM) && a->hfp_up) rf_send(a, a->dlci, RF_DISC | RF_PF, true, -1, NULL, 0);
    for (unsigned i = HEADSET_LINKS; i--;) if (!a->gone) close_link(a, i);      /* (gone: the kernel has) */
    a->hfp_up = a->slc = a->a2dp_up = a->streaming = false;
}

static bool links_open(Headset *a)
{
    NovaHeadsetAsk q = { .op = HEADSET_CONNECT };
    if (!ask(a, &q)) return false;
    if (a->about.stereo) a2dp_connect(a);
    if (a->about.channel && !a->gone) hfp_connect(a);
    if (!a->hfp_up) close_link(a, HEADSET_RFCOMM);
    if (!a->a2dp_up) {
        close_link(a, HEADSET_MEDIA);
        close_link(a, HEADSET_SIGNAL);
    }
    return a->hfp_up || a->a2dp_up;
}

static bool links_lost(const Headset *a)
{
    return !(a->open & HEADSET_UP) || (a->port[HF_OUT].on && (!is_open(a, HEADSET_RFCOMM) || !a->hfp_up)) ||
           (a->port[A2DP_OUT].on && (!is_open(a, HEADSET_SIGNAL) || !is_open(a, HEADSET_MEDIA) || !a->a2dp_up));
}

static void run_headset(Headset *a)
{
    UINT64 retry = 0;
    bool up = false;
    while (!a->gone) {
        UINT64 now = now_ms();
        if (!up) {
            bool kicked = InterlockedExchange(&a->kick, 0);
            if (now < retry && !kicked) { Sleep(100); continue; }
            if (kicked) Say("[BTHAUD] %s: it connected to us; its profiles now", a->about.name);
            up = links_open(a);
            if (up) attach(a);
            else {
                links_close(a);
                retry = now_ms() + RETRY_MS;
            }
            continue;
        }
        if (a->a2dp_up) a2dp_pump(a, now);
        if (a->hfp_up) hfp_pump(a, now);
        if (links_lost(a) && !a->gone) {
            Say("[BTHAUD] %s: disconnected; trying again in %u s", a->about.name, RETRY_MS / 1000);
            detach(a);
            links_close(a);
            up = false;
            retry = now_ms() + RETRY_MS;
            continue;
        }
        UINT64 end = now + TICK_MS, t;                          /* (what it sent meanwhile, and until the next tick) */
        do t = now_ms(); while (hear(a, t < end ? (unsigned)(end - t) : 0) || now_ms() < end);
    }
    detach(a);
    links_close(a);
}

static DWORD WINAPI headset_thread(LPVOID arg)
{
    SetThreadPriority(GetCurrentThread(), -6);                  /* (of the real-time class: just below the mixer) */
    run_headset(arg);
    return 0;
}

/* -----------------------------------------------------------------------
 * Which there are
 * ----------------------------------------------------------------------- */
static bool port_init(Port *p, unsigned rate, unsigned channels, unsigned frames, const char *what, const char *end, const char *key, const NovaHeadset *h)
{
    InitializeSRWLock(&p->lock);
    p->rate = rate;
    p->channels = channels;
    p->frames = frames;
    p->on = false;
    snprintf(p->n.name, sizeof(p->n.name), "%s (%s%s)", what, h->name, end);
    snprintf(p->n.key, sizeof(p->n.key), "%s %02x:%02x:%02x:%02x:%02x:%02x", key, h->addr[5], h->addr[4], h->addr[3], h->addr[2], h->addr[1], h->addr[0]);
    p->ring = calloc(frames * channels, sizeof(short));
    return p->ring != NULL;
}

static void headset_came(Headset *a, const NovaHeadset *h)
{
    memset(a, 0, sizeof(*a));
    a->about = *h;
    a->about.name[sizeof(a->about.name) - 1] = 0;
    h = &a->about;
    bool ok = port_init(&a->port[HF_OUT], HF_RATE, 2, HF_FRAMES, "Headset", " Hands-Free", "BTHHFP", h) &&
              port_init(&a->port[HF_IN], HF_RATE, 1, HF_FRAMES, "Headset", " Hands-Free", "BTHHFP", h) &&
              port_init(&a->port[A2DP_OUT], 48000, 2, A2DP_FRAMES, "Headphones", "", "BTHA2DP", h);
    a->thread = ok ? CreateThread(NULL, 0, headset_thread, a, 0, NULL) : NULL;
    if (a->thread) Say("[BTHAUD] %s:%s%s", h->name, h->channel ? " Hands-Free" : "", h->stereo ? " Audio Sink" : "");
    else {
        for (int i = 0; i < PORTS; i++) free(a->port[i].ring);
        a->about.id = 0;                                        /* (tried again the next time something changes) */
    }
}

static void headset_went(Headset *a)
{
    InterlockedExchange(&a->gone, 1);
    WaitForSingleObject(a->thread, INFINITE);
    CloseHandle(a->thread);
    AcquireSRWLockExclusive(&g_lock);                           /* (the mixer is not at a ring of its) */
    a->about.id = 0;
    for (int i = 0; i < PORTS; i++) { free(a->port[i].ring); a->port[i].ring = NULL; }
    ReleaseSRWLockExclusive(&g_lock);
}

DWORD WINAPI Headsets(LPVOID arg)
{
    (void)arg;
    static NovaHeadsets s;
    crc_init();
    for (;;) {
        if (NtNovaAudioCtl(g_cards, SOUND_HEADSETS, s.changes, &s)) { Sleep(1000); continue; }
        for (int i = 0; i < NOVASOUND_HEADSETS; i++) {
            Headset *a = &g_headset[i];
            const NovaHeadset *now = NULL;
            for (unsigned k = 0; k < s.count; k++) if (a->about.id && s.set[k].id == a->about.id) now = &s.set[k];
            if (!a->about.id) continue;
            if (!now) headset_went(a);
            else if (now->kicks != a->about.kicks) { a->about.kicks = now->kicks; InterlockedExchange(&a->kick, 1); }
        }
        for (unsigned k = 0; k < s.count; k++) {
            Headset *room = NULL;
            bool known = false;
            for (int i = 0; i < NOVASOUND_HEADSETS; i++) {
                known |= g_headset[i].about.id == s.set[k].id;
                if (!g_headset[i].about.id) room = &g_headset[i];
            }
            if (!known && room) headset_came(room, &s.set[k]);
        }
    }
}

/* -----------------------------------------------------------------------
 * For the mixer: like the kernel's sound cards (it holds g_lock)
 * ----------------------------------------------------------------------- */
void HeadsetCards(NovaSoundState *s)
{
    for (int i = 0; i < NOVASOUND_HEADSETS; i++)
        for (int k = 0; k < PORTS; k++) {
            Port *p = &g_headset[i].port[k];
            if (!p->on || s->count == MAX_DEVICES) continue;
            AcquireSRWLockShared(&p->lock);
            s->card[s->count++] = (NovaSoundCard){ .id = p->id, .input = k == HF_IN, .rate = p->rate, .channels = p->channels, .at = p->at };
            ReleaseSRWLockShared(&p->lock);
        }
}

static LONG_PTR carry(Port *p, const NovaSoundIo *io, bool out)
{
    short *b = (short *)(ULONG_PTR)io->buffer;
    unsigned n = 0;
    AcquireSRWLockExclusive(&p->lock);
    if (out) {
        for (; n < io->frames; n++) {
            unsigned long long f = io->at + n;
            if (f < p->at || f >= p->at + p->frames) continue;  /* (played already, or too far ahead) */
            memcpy(p->ring + f % p->frames * 2, b + 2 * n, 4);
        }
        n = 0;
    } else {
        if (p->at - p->read > p->frames) p->read = p->at - p->frames;
        for (; n < io->frames && p->read < p->at; n++) b[n] = p->ring[p->read++ % p->frames];
    }
    ReleaseSRWLockExclusive(&p->lock);
    return n;
}

LONG_PTR CardCtl(unsigned op, unsigned id, void *arg)
{
    if (id < HEADSET_DEVICES) return NtNovaAudioCtl(g_cards, op, op == SOUND_NAME || op == SOUND_RECORD ? id : 0, arg);
    for (int i = 0; i < NOVASOUND_HEADSETS; i++)
        for (int k = 0; k < PORTS; k++) {
            Headset *a = &g_headset[i];
            Port *p = &a->port[k];
            if (!p->on || p->id != id) continue;
            switch (op) {
            case SOUND_NAME:
                *(NovaSoundName *)arg = p->n;
                return 0;
            case SOUND_RECORD:
                AcquireSRWLockExclusive(&p->lock);
                p->read = p->at;
                ReleaseSRWLockExclusive(&p->lock);
                InterlockedExchange(&a->rec, arg != NULL);
                return 0;
            case SOUND_PLAY:
            case SOUND_RECORDED:
                return carry(p, arg, op == SOUND_PLAY);
            }
        }
    return -1;
}
