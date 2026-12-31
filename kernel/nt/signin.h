/*
 * signin.h — asking the Wi-Fi service (userland/programs/wlansvc.c) to sign
 * in to a network: userland/include/novasignin.h says what and how
 */
#pragma once

#include "../include/types.h"
#include "../../userland/include/novasignin.h"

/* Ask @q; its answer comes in @q.  Sleeps until then: false if the service
 * does not answer (it is not running) */
bool   SigninAsk(NovaSignin *q);
/* SYSTEM_CTL_SIGNIN: the service's answer to the last question, and the next */
UINT64 SigninServe(UINT64 ptr);
