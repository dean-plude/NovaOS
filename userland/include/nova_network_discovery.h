/* NovaOS discovery UI's query and acknowledgement in netprofm.dll.
 * The public INetwork COM API owns category changes. */
#pragma once

#include <windows.h>

typedef struct {
    GUID id;
    WCHAR name[64];
} NovaNetworkDiscovery;

typedef HRESULT (WINAPI *NovaGetNetworkDiscoveryFn)(NovaNetworkDiscovery *prompt);
typedef HRESULT (WINAPI *NovaDismissNetworkDiscoveryFn)(const GUID *id);
