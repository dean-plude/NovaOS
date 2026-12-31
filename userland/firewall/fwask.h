/* fwask.h — FirewallAsk: the firewall service, from a program or DLL */
#pragma once
#include "../include/novafw.h"

/* @op is a NOVAFWC_*, @req what novafw.h says it takes (NULL: nothing),
 * which gets the answer.  0 or an HRESULT: 0x800706D9 (EPT_S_NOT_REGISTERED,
 * as on Windows) when the service is not running, after a few seconds */
unsigned FirewallAsk(unsigned op, void *req, int *result);
