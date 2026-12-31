/*
 * version.c — the version stamped in the kernel image (see version.h)
 *
 * The field is a marker followed by the version, in the image's data.
 * tools/mkupdate.py finds the marker in kernel.elf (it occurs exactly
 * once: nothing else spells it, and NovaVersionMark hands out this
 * field's own bytes rather than a second copy) and writes another
 * version after it.
 */

#include "version.h"
#include "../lib/string.h"

__attribute__((used, aligned(16)))
static volatile const char g_stamp[NOVA_STAMP_MARK_LEN + NOVA_STAMP_VER_MAX] =
    "NovaOS-version-stamp:" NOVA_VERSION;

_Static_assert(sizeof("NovaOS-version-stamp:") - 1 == NOVA_STAMP_MARK_LEN, "marker length");
_Static_assert(sizeof(NOVA_VERSION) <= NOVA_STAMP_VER_MAX, "version too long");

const char *NovaVersionMark(void) { return (const char *)g_stamp; }

/* The test fault field (version.h): the marker, then zeros */
__attribute__((used, aligned(16)))
static volatile const char g_fault[NOVA_FAULT_MARK_LEN + NOVA_FAULT_MAX] = "NovaOS-test-fault:";

_Static_assert(sizeof("NovaOS-test-fault:") - 1 == NOVA_FAULT_MARK_LEN, "fault marker length");

const char *NovaTestFault(void)
{
    static char fault[NOVA_FAULT_MAX];
    for (int i = 0; i < NOVA_FAULT_MAX - 1; i++) fault[i] = g_fault[NOVA_FAULT_MARK_LEN + i];
    fault[NOVA_FAULT_MAX - 1] = '\0';
    return fault;
}

const char *NovaVersion(void)
{
    static char ver[NOVA_STAMP_VER_MAX];
    if (!ver[0]) {                                  /* (read through volatile: the stamp, not the constant) */
        for (int i = 0; i < NOVA_STAMP_VER_MAX - 1; i++) ver[i] = g_stamp[NOVA_STAMP_MARK_LEN + i];
        ver[NOVA_STAMP_VER_MAX - 1] = '\0';
        if (!ver[0]) strcpy(ver, "?");
    }
    return ver;
}
