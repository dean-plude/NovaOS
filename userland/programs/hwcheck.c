/* Hardware driver checks against the reference device models. */
#include <string.h>

#include "hardware_diagnostics_client.h"

int main(int argc, char **argv)
{
    uint32_t operation = NOVA_HWDIAG_HARDWARE;
    if (argc > 1 && !_stricmp(argv[1], "mic"))
        operation = argc > 2 && !_stricmp(argv[2], "sleep") ?
                    NOVA_HWDIAG_MICROPHONES_SLEEP : NOVA_HWDIAG_MICROPHONES;
    return run_diagnostic(operation, "hwcheck");
}
