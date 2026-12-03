#pragma once
#include <stdint.h>

void NovaWmSceneStep(uint64_t epoch, uint32_t session);
int NovaWmSceneEnabled(void);
int NovaWmSceneRejectOrdinary(void);
