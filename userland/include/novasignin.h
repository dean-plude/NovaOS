/*
 * novasignin.h — signing in to a Wi-Fi network, outside the kernel
 *
 * The kernel drives the adapter (kernel/nt/wdi.c) and does the 4-way
 * handshake that gives it its keys (kernel/nt/wpa.c).  What comes before
 * that is the Wi-Fi service's (programs/wlansvc.c): WPA3-Personal's SAE,
 * and the 802.1X sign-in of an Enterprise network, with TLS and the
 * certificates.  The service waits in
 *
 *   NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_SIGNIN, NovaSignin *)
 *
 * for a question, and gives its answer when it comes back for the next
 * one.  Only a program that runs as administrator may, as the
 * services do.
 *
 * Everything here is plain C (no windows.h): the kernel includes it too.
 */
#pragma once

#define SIGNIN_FRAME 1600       /* the largest frame either way */

enum {
    SIGNIN_NONE,                /* (the first call has no answer to give) */
    /* 802.1X: @user signs in with @secret, a password (PEAP), or without
     * one with a personal certificate (EAP-TLS: @user's, or the newest).
     * result: NOVAWLAN_OK, _KEY_FORMAT or _NO_CERT */
    SIGNIN_EAP_START,
    /* An EAPOL frame from the access point, @data: the reply in @data,
     * @len bytes (0: none).  result: SIGNIN_MORE; NOVAWLAN_OK, signed in,
     * with @pmk; or the NOVAWLAN_* that says why not */
    SIGNIN_EAP_FRAME,
    /* SAE with @secret, the password, from @sta to @ap */
    SIGNIN_SAE_START,
    /* What the driver reported, @type (WDI_SAE_INDICATION_TYPE_*), with the
     * access point's frame in @data: what to have it do (@sae).
     * result: SIGNIN_MORE, NOVAWLAN_OK with @pmk, or NOVAWLAN_FAILED */
    SIGNIN_SAE_MESSAGE,
    SIGNIN_END,                 /* forget it all */
};
#define SIGNIN_MORE 1

typedef struct {
    unsigned int   op, seq;                     /* (seq: the kernel's, an answer goes with its question) */
    unsigned int   adapter;                     /* (each adapter's sign-in is its own) */
    int            result;
    char           service[64];                 /* the adapter's driver, for the log */
    char           user[128], secret[128];
    unsigned char  sta[6], ap[6];
    unsigned int   type;
    unsigned int   len;
    unsigned char  data[SIGNIN_FRAME];
    unsigned char  pmk[32];
    struct {                                    /* SIGNIN_SAE_MESSAGE */
        int            answer;                  /* WDI_SAE_REQUEST_TYPE_*, or -1: nothing to do */
        unsigned int   status;                  /* a failure's (WDI_SAE_STATUS_*) */
        int            confirmed;               /* the station sent its confirm */
        unsigned char  scalar[32], element[64], confirm[32], token[64];
        unsigned short send_confirm;
        unsigned char  token_len;
    } sae;
} NovaSignin;
