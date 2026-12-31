/*
 * os.h — what the Wi-Fi service's protocol code (eap.c, sae.c, tls.c,
 * pfx.c) needs around it: plain C, so that its tests run on the build
 * machine too (tests/host)
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t  UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;

void Say(const char *fmt, ...);                 /* a line in the log */
void RandomBytes(UINT8 *out, size_t len);
