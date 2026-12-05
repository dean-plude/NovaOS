/* Only the QEMU self-test may expose the physical WDDM render path before
 * real legacy GPUs have passed initialization and DMA validation. */
#include "dxgkfixture.h"
#include "../hal/fwcfg.h"
#include "../lib/string.h"

bool DxgkTestPhysicalFixture(const char *service, NT_DEVICE_OBJECT *pdo)
{
    if (!NtDrvTestSigning() || strcmp(service, "WddmPhys")) return false;
    const NtDriver *drv = NtDrvFind(service);
    if (!drv || strcmp(drv->image, "wddmphys.sys")) return false;
    UINT16 id[2];
    if (NtPnpConfig(pdo, false, id, 0, sizeof(id)) != sizeof(id) || id[0] != 0x1234 || id[1] != 0x11e8)
        return false;
    char token[8];
    return FwCfgFile("opt/novaos/wddm-physical-fixture", token, sizeof(token)) == 3 && !memcmp(token, "edu", 3);
}
