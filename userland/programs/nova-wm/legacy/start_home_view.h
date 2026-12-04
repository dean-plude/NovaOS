/* Shared Start Home painting after the desktop resolves tiles and assets. */
#pragma once

#include "start_search_view.h"
#include "../../../../include/nova_wm_start_home.h"

unsigned StartHomeIconSide(unsigned section);
void StartPaintHomeSnapshot(const NovaWmStartHomePaint *snapshot, StartGetIconPixels pixels, void *context,
                            const UINT32 *picture);
