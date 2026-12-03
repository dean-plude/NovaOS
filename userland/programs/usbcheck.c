/* USB HID and virtio-input report parser checks. */
#include "hardware_diagnostics_client.h"

int main(void)
{
    return run_diagnostic(NOVA_HWDIAG_USB, "usbcheck");
}
