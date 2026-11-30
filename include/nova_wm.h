/* Private control protocol between the NovaOS kernel and nova-wm.exe. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define NOVA_WM_PROTOCOL_VERSION 1
#define NOVA_WM_WAIT_MAX_MS 1000

enum {
    NOVA_WM_REGISTER = 1,
    NOVA_WM_WAIT = 2,
    NOVA_WM_ACK = 3,
};

enum {
    NOVA_WM_EVENT_NONE = 0,
    NOVA_WM_EVENT_PING = 1,
};

typedef struct NovaWmRequest {
    uint32_t size;
    uint16_t version;
    uint16_t operation;
    uint64_t epoch;
    uint64_t sequence;
    uint32_t wait_ms;
    uint32_t reserved;
} NovaWmRequest;

typedef struct NovaWmReply {
    uint32_t size;
    uint16_t version;
    uint16_t event;
    uint64_t epoch;
    uint64_t sequence;
    uint32_t session;
    uint32_t reserved;
} NovaWmReply;

_Static_assert(sizeof(NovaWmRequest) == 32, "WM request ABI");
_Static_assert(sizeof(NovaWmReply) == 32, "WM reply ABI");
_Static_assert(offsetof(NovaWmRequest, sequence) == 16, "WM request sequence ABI");
_Static_assert(offsetof(NovaWmReply, session) == 24, "WM reply session ABI");
