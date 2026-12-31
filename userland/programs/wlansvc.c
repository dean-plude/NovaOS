/*
 * wlansvc.exe — the Wi-Fi service ("WlanSvc", as Windows' WLAN AutoConfig)
 *
 * Signs in to the networks that ask for more than a key handshake: SAE,
 * WPA3-Personal's password check (wlansvc/sae.c), and the 802.1X sign-in of
 * WPA2- and WPA3-Enterprise (wlansvc/eap.c: PEAP with a user name and
 * password, or EAP-TLS with a certificate), with its TLS session
 * (wlansvc/tls.c) and the machine's certificates (wlansvc/certs.c).
 *
 * The kernel, which drives the adapter, asks (novasignin.h): each frame the
 * access point sends comes here, and what to send back, and in the end the
 * key the sign-in made, goes to the kernel.  It runs as the system, which
 * alone may answer and may read the certificates' private keys.
 */
#include <windows.h>
#include <winsvc.h>
#include <winternl.h>
#include <novasys.h>
#include <novasignin.h>
#include <novawlan.h>
#include <stdarg.h>
#include "wlansvc/certs.h"
#include "wlansvc/eap.h"
#include "wlansvc/sae.h"
#include "wlansvc/tls.h"

#define ADAPTERS 8

/* What the driver reports and is told (kernel/nt/wdi.h) */
enum { SAE_COMMIT_NEEDED, SAE_COMMIT_RESPONSE, SAE_CONFIRM_RESPONSE, SAE_ERROR, SAE_CONFIRM_AGAIN };
enum { SEND_COMMIT, SEND_CONFIRM, SEND_FAILURE, SEND_SUCCESS };
enum {
    ST_INTERNAL = 3, ST_COMMIT_MALFORMED = 11, ST_COMMIT_REFUSED = 12, ST_COMMIT_GROUP = 14, ST_COMMIT_REFLECTED = 17,
    ST_CONFIRM_STATE = 30, ST_CONFIRM_MALFORMED = 31, ST_CONFIRM_WRONG = 35,
};

typedef struct {
    enum { NOTHING, EAP, SAE } what;
    /* 802.1X */
    EapPeer            eap;
    mbedtls_x509_crt   roots, chain;
    mbedtls_pk_context key;
    char               cert[64];                    /* the certificate's name ("": PEAP) */
    /* SAE */
    SaeState           sae;
    char               password[64];
    enum { IDLE, COMMITTED, CONFIRMED, DONE, FAILED } stage;
} Signin;
static Signin g_signins[ADAPTERS];                  /* (one for each adapter) */

static SERVICE_STATUS_HANDLE g_status;
static SERVICE_STATUS g_st;

void Say(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(line) - 2) n = sizeof(line) - 2;
    strcpy(line + n, "\n");
    OutputDebugStringA(line);
}

static void forget(Signin *s)
{
    if (s->what == EAP) {
        EapClear(&s->eap);
        mbedtls_x509_crt_free(&s->roots);
        if (s->cert[0]) {
            mbedtls_x509_crt_free(&s->chain);
            mbedtls_pk_free(&s->key);
        }
    }
    SaeClear(&s->sae);
    SecureZeroMemory(s, sizeof(*s));
}

/* -----------------------------------------------------------------------
 * 802.1X
 * ----------------------------------------------------------------------- */
static int eap_start(Signin *s, NovaSignin *q)
{
    s->what = EAP;
    CertRoots(&s->roots, NULL);
    if (q->secret[0]) return EapStart(&s->eap, q->user, q->secret) ? NOVAWLAN_OK : NOVAWLAN_KEY_FORMAT;
    /* (EAP-TLS: as the user, else as the certificate) */
    static Personal list[PERSONAL_MAX];
    int n = CertPersonal(list), i = CertPersonalFor(list, n, q->user);
    if (i < 0) return q->user[0] ? NOVAWLAN_NO_CERT : NOVAWLAN_NEEDS_USER;
    if (!CertPersonalLoad(&list[i], &s->chain, &s->key)) {
        Say("[EAP] The certificate %s or its key could not be read", list[i].name);
        return NOVAWLAN_NO_CERT;
    }
    snprintf(s->cert, sizeof(s->cert), "%s", list[i].name[0] ? list[i].name : "?");
    return EapStartCert(&s->eap, q->user[0] ? q->user : list[i].name, 0) ? NOVAWLAN_OK : NOVAWLAN_KEY_FORMAT;
}

static int eap_frame(Signin *s, NovaSignin *q)
{
    static UINT8 frame[SIGNIN_FRAME];
    UINT32 n = q->len;
    q->len = 0;
    if (s->what != EAP || n > sizeof(frame)) return NOVAWLAN_FAILED;
    memcpy(frame, q->data, n);
    TlsUse(&s->roots, s->cert[0] ? &s->chain : NULL, s->cert[0] ? &s->key : NULL);
    int r = EapReceive(&s->eap, frame, n, q->data, &q->len);
    const char *server = s->eap.server[0] ? s->eap.server : "?";
    switch (r) {
    case EAP_DROP:
        Say("[EAP] %s: EAP packet dropped: %s", q->service, s->eap.why ? s->eap.why : "?");
        return SIGNIN_MORE;
    case EAP_SUCCESS:
        memcpy(q->pmk, s->eap.msk, sizeof(q->pmk));     /* (the PMK: the MSK's first half) */
        if (s->cert[0])
            Say("[EAP] %s: signed in as %s with EAP-TLS (certificate %s) to server %s: EAP-Success, PMK from "
                "the TLS keys", q->service, s->eap.identity, s->cert, server);
        else
            Say("[EAP] %s: signed in as %s with PEAP (MS-CHAPv2) to server %s: EAP-Success, PMK from the tunnel",
                q->service, s->eap.identity, server);
        return NOVAWLAN_OK;
    case EAP_FAILURE:
        Say("[EAP] %s: the sign-in failed: %s", q->service, s->eap.why ? s->eap.why : "EAP-Failure");
        return s->eap.result == EAP_RESULT_BAD_PASSWORD ? NOVAWLAN_BAD_KEY :
               s->eap.result == EAP_RESULT_UNTRUSTED ? NOVAWLAN_UNTRUSTED :
               s->eap.result == EAP_RESULT_CERT_REFUSED ? NOVAWLAN_CERT_REFUSED : NOVAWLAN_FAILED;
    }
    return SIGNIN_MORE;
}

/* -----------------------------------------------------------------------
 * SAE
 * ----------------------------------------------------------------------- */
static int sae_start(Signin *s, NovaSignin *q)
{
    s->what = SAE;
    if (strlen(q->secret) >= sizeof(s->password)) return NOVAWLAN_KEY_FORMAT;
    strcpy(s->password, q->secret);
    return NOVAWLAN_OK;
}

static int sae_fail(Signin *s, NovaSignin *q, unsigned status, const char *why)
{
    Say("[SAE] %s: %s", q->service, why);
    s->stage = FAILED;
    q->sae.answer = SEND_FAILURE;
    q->sae.status = status;
    return NOVAWLAN_FAILED;
}

static void send_commit(Signin *s, NovaSignin *q)
{
    q->sae.answer = SEND_COMMIT;
    memcpy(q->sae.scalar, s->sae.scalar, sizeof(q->sae.scalar));
    memcpy(q->sae.element, s->sae.element, sizeof(q->sae.element));
    memcpy(q->sae.token, s->sae.token, q->sae.token_len = s->sae.token_len);
}

static void send_confirm(Signin *s, NovaSignin *q)
{
    q->sae.answer = SEND_CONFIRM;
    SaeConfirm(&s->sae, &q->sae.send_confirm, q->sae.confirm);
}

/* What the driver reported, answered: the commit when it asks for one
 * (again, with a token, if the access point asked for that), the confirm
 * after the access point's commit, success after its confirm */
static int sae_message(Signin *s, NovaSignin *q)
{
    SaeFrame f;
    UINT32 n = q->len;
    memset(&q->sae, 0, sizeof(q->sae));
    q->sae.answer = -1;
    if (s->what != SAE || n > SIGNIN_FRAME) return NOVAWLAN_FAILED;
    switch (q->type) {
    case SAE_COMMIT_NEEDED:
        if (!SaeCommit(&s->sae, s->password, q->sta, q->ap))
            return sae_fail(s, q, ST_INTERNAL, s->sae.why ? s->sae.why : "no commit");
        Say("[SAE] %s: commit (group %u) to the access point", q->service, SAE_GROUP);
        s->stage = COMMITTED;
        send_commit(s, q);
        break;
    case SAE_COMMIT_RESPONSE:
        if (!n || !SaeParseCommit(q->data, n, &f))
            return sae_fail(s, q, ST_COMMIT_MALFORMED, "the access point's commit is malformed");
        if (f.status == SAE_STATUS_ANTI_CLOGGING) {         /* (busy: the commit again, with its token) */
            s->sae.token_len = (UINT8)(f.token_len < SAE_TOKEN_MAX ? f.token_len : SAE_TOKEN_MAX);
            memcpy(s->sae.token, f.token, s->sae.token_len);
            Say("[SAE] %s: the access point asked for an anti-clogging token: committing again", q->service);
            send_commit(s, q);
        } else if (f.status || f.group != SAE_GROUP) {
            return sae_fail(s, q, f.status ? ST_COMMIT_REFUSED : ST_COMMIT_GROUP,
                            f.status == SAE_STATUS_GROUP_REFUSED || f.group != SAE_GROUP ?
                            "the access point does not take SAE group 19 (P-256), the only one NovaOS has" :
                            "the access point refused the commit");
        } else if (!SaeProcessCommit(&s->sae, f.scalar, f.element)) {
            return sae_fail(s, q, ST_COMMIT_REFLECTED, s->sae.why);
        } else {
            Say("[SAE] %s: the access point's commit is good: confirm to it", q->service);
            s->stage = CONFIRMED;
            send_confirm(s, q);
        }
        break;
    case SAE_CONFIRM_AGAIN:
        if (s->stage == CONFIRMED) send_confirm(s, q);
        break;
    case SAE_CONFIRM_RESPONSE:
        if (s->stage != CONFIRMED) return sae_fail(s, q, ST_CONFIRM_STATE, "a confirm before the commits");
        q->sae.confirmed = 1;
        if (!n || !SaeParseConfirm(q->data, n, &f) || f.status || !f.confirm)
            return sae_fail(s, q, ST_CONFIRM_MALFORMED, "the access point's confirm is malformed");
        if (!SaeVerifyConfirm(&s->sae, f.send_confirm, f.confirm)) return sae_fail(s, q, ST_CONFIRM_WRONG, s->sae.why);
        Say("[SAE] %s: the access point's confirm is good: authenticated (PMKID %02x%02x%02x%02x...)",
            q->service, s->sae.pmkid[0], s->sae.pmkid[1], s->sae.pmkid[2], s->sae.pmkid[3]);
        memcpy(q->pmk, s->sae.pmk, sizeof(q->pmk));
        s->stage = DONE;
        q->sae.answer = SEND_SUCCESS;
        return NOVAWLAN_OK;
    case SAE_ERROR: {
        UINT32 status = 0;
        if (n >= sizeof(status)) memcpy(&status, q->data, sizeof(status));
        Say("[SAE] %s: the driver ended SAE (status %u)", q->service, status);
        q->sae.confirmed = s->stage == CONFIRMED;
        s->stage = FAILED;
        return NOVAWLAN_FAILED;
    }
    }
    q->sae.confirmed = s->stage == CONFIRMED;
    return SIGNIN_MORE;
}

/* -----------------------------------------------------------------------
 * The service
 * ----------------------------------------------------------------------- */
static int answer(NovaSignin *q)
{
    if (q->adapter >= ADAPTERS) return NOVAWLAN_FAILED;
    Signin *s = &g_signins[q->adapter];
    int r = NOVAWLAN_OK;
    switch (q->op) {
    case SIGNIN_EAP_START:   forget(s); r = eap_start(s, q); break;
    case SIGNIN_EAP_FRAME:   r = eap_frame(s, q); break;
    case SIGNIN_SAE_START:   forget(s); r = sae_start(s, q); break;
    case SIGNIN_SAE_MESSAGE: r = sae_message(s, q); break;
    case SIGNIN_END:         forget(s); break;
    }
    SecureZeroMemory(q->secret, sizeof(q->secret));
    return r;
}

/* Certificates that a NovaOS up to 0.2.2 kept for the kernel, in
 * HKLM\SECURITY\NovaOS\Personal\<00 on> (Certificates, Key), into the store
 * they are in now */
static void take_over_old_store(void)
{
    HKEY old;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SECURITY\\NovaOS\\Personal", 0, KEY_READ, &old)) return;
    static BYTE certs[32768], key[32768];
    char sub[8], err[96];
    int lost = 0;
    for (int i = 0; i < 8; i++) {
        HKEY k;
        DWORD cn = sizeof(certs), kn = sizeof(key);
        mbedtls_x509_crt chain;
        mbedtls_pk_context pk;
        snprintf(sub, sizeof(sub), "%02d", i);
        if (RegOpenKeyExA(old, sub, 0, KEY_READ, &k)) break;
        mbedtls_x509_crt_init(&chain);
        mbedtls_pk_init(&pk);
        if (RegQueryValueExA(k, "Certificates", NULL, NULL, certs, &cn) || RegQueryValueExA(k, "Key", NULL, NULL, key, &kn) ||
            !CertParse(&chain, certs, cn) || mbedtls_pk_parse_key(&pk, key, kn, NULL, 0, CertRandom, NULL) ||
            (!CertPersonalAdd(&chain, &pk, err, sizeof(err)) && !strstr(err, "already")))
            lost++;
        mbedtls_x509_crt_free(&chain);
        mbedtls_pk_free(&pk);
        RegCloseKey(k);
        SecureZeroMemory(key, sizeof(key));
    }
    RegCloseKey(old);
    if (lost) { Say("[WLAN] %d certificate%s of the old personal store could not be read", lost, lost == 1 ? "" : "s"); return; }
    if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SECURITY\\NovaOS", 0, KEY_ALL_ACCESS, &old)) {
        RegDeleteTreeA(old, "Personal");
        RegCloseKey(old);
    }
}

static void report(DWORD state)
{
    g_st.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_st.dwCurrentState = state;
    g_st.dwControlsAccepted = 0;
    SetServiceStatus(g_status, &g_st);
}

static DWORD WINAPI handler(DWORD control, DWORD type, LPVOID data, LPVOID ctx)
{
    (void)type; (void)data; (void)ctx;
    return control == SERVICE_CONTROL_INTERROGATE ? 0 : ERROR_CALL_NOT_IMPLEMENTED;
}

static void WINAPI service_main(DWORD argc, LPWSTR *argv)
{
    (void)argc;
    static NovaSignin q;
    g_status = RegisterServiceCtrlHandlerExW(argv[0], handler, NULL);
    report(SERVICE_RUNNING);
    if (!CertInit()) Say("[WLAN] Mbed TLS did not start");
    take_over_old_store();
    static Personal list[PERSONAL_MAX];
    mbedtls_x509_crt roots;
    int builtin, all = CertRoots(&roots, &builtin), mine = CertPersonal(list);
    mbedtls_x509_crt_free(&roots);
    Say("[WLAN] Wi-Fi service running: %d trusted roots, %d added; %d personal certificate%s", all, all - builtin,
        mine, mine == 1 ? "" : "s");
    while (NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_SIGNIN, &q)) q.result = answer(&q);
    report(SERVICE_STOPPED);
}

int main(void)
{
    SERVICE_TABLE_ENTRYW table[] = { { (LPWSTR)L"WlanSvc", service_main }, { NULL, NULL } };
    if (StartServiceCtrlDispatcherW(table)) return 0;
    printf("wlansvc: the Wi-Fi service; the service control manager starts it (error %lu)\n", (unsigned long)GetLastError());
    return 1;
}
