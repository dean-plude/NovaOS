#include "um_internal.h"
#include "../ke/printf.h"
#include "../lib/string.h"
#include "../nt/ntapi.h"
#include "../../include/nova_appx_deployment.h"

static NT_DRIVER_OBJECT g_appx_driver;
static NtDriver g_appx_transport = { .obj = &g_appx_driver, .started = true };

static bool exact_identity(const NovaAppxIdentity *identity)
{
    unsigned separators = 0;
    for (unsigned i = 0; i < sizeof(identity->full); i++) {
        char ch = identity->full[i];
        if (!ch) return i && identity->full[0] != '_' && separators == 4;
        if (ch == '_') separators++;
        else if (!(ch >= 'A' && ch <= 'Z') && !(ch >= 'a' && ch <= 'z') &&
                 !(ch >= '0' && ch <= '9') && ch != '-' && ch != '.') return false;
    }
    return false;
}

static bool identity_input(const NT_IO_STACK_LOCATION *stack, const NovaAppxIdentity *identity)
{
    return stack->Parameters.DeviceIoControl.InputBufferLength == sizeof(*identity) &&
           !stack->Parameters.DeviceIoControl.OutputBufferLength && identity && exact_identity(identity);
}

static NT_STATUS retire_owner(const NovaAppxIdentity *identity)
{
    UINT32 rid = um_caller_rid();
    if (!rid) return STATUS_ACCESS_DENIED;
    char sid[80], key[640];
    um_account_sid_string(rid, sid, sizeof(sid));
    ksnprintf(key, sizeof(key), "User\\%s\\" NOVA_APPX_USER_REPO "\\Packages\\%s", sid, identity->full);
    if (um_registry_key_exists(key)) return STATUS_ACCESS_DENIED;

    ksnprintf(key, sizeof(key), "Machine\\" NOVA_APPX_MACHINE_REPO "\\Packages\\%s\\Owners\\%s",
              identity->full, sid);
    if (!um_registry_key_exists(key)) return STATUS_SUCCESS;
    return um_registry_delete_tree(key) ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
}

/* Under the filesystem lock, stop exposing the directory at the package
 * path before any files can be removed. Existing images and in-progress
 * loaders pin their files. Open handles also keep the stage in place. */
static bool stage_has_refs(const RamNode *node)
{
    if (node->refs || node->pins) return true;
    for (const RamNode *child = node->child; child; child = child->next)
        if (stage_has_refs(child)) return true;
    return false;
}

static NT_STATUS quarantine_stage(const NovaAppxIdentity *identity)
{
    if (!um_caller_is_admin()) return STATUS_ACCESS_DENIED;
    char expected[RAMFS_PATH_MAX], saved[RAMFS_PATH_MAX], key[640];
    if (strlen(identity->full) + sizeof(NOVA_APPX_STAGE_ROOT "\\" NOVA_APPX_QUARANTINE "\\") > sizeof(expected))
        return STATUS_INVALID_PARAMETER;
    ksnprintf(expected, sizeof(expected), NOVA_APPX_STAGE_ROOT "\\%s", identity->full);
    ksnprintf(key, sizeof(key), "Machine\\" NOVA_APPX_MACHINE_REPO "\\Packages\\%s", identity->full);
    if (!um_registry_get_sz(key, "Path", saved, sizeof(saved)))
        return STATUS_ACCESS_DENIED;
    for (size_t i = 0; ; i++) {
        char a = saved[i], b = expected[i];
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) return STATUS_ACCESS_DENIED;
        if (!a) break;
    }
    UINT32 complete;
    if (!um_registry_get_dword(key, "OwnershipComplete", &complete) || complete != 1)
        return STATUS_ACCESS_DENIED;
    strcat(key, "\\Owners");
    UmRegKeyInfo owners;
    if (!um_registry_query_key(key, &owners) || owners.subkeys) return STATUS_ACCESS_DENIED;

    FsLock();
    RamNode *container = RamfsResolve(NULL, NOVA_APPX_STAGE_ROOT);
    if (!container || !container->dir) { FsUnlock(); return STATUS_OBJECT_NAME_NOT_FOUND; }
    RamNode *stage = RamfsFind(container, identity->full);
    NT_STATUS status = STATUS_SUCCESS;
    if (stage) {
        if (!stage->dir || (stage->attrs & 0x400u)) status = STATUS_ACCESS_DENIED;
        else if (stage_has_refs(stage) || UmAppxGraphUses(expected)) status = NT_STATUS_DEVICE_BUSY;
        else {
            RamNode *quarantine = RamfsCreate(container, NOVA_APPX_QUARANTINE, true);
            if (!quarantine || (quarantine->attrs & 0x400u) ||
                !RamfsRename(stage, quarantine, identity->full, false)) status = STATUS_ACCESS_DENIED;
        }
    }
    FsUnlock();
    return status;
}

static NT_API NT_STATUS appx_dispatch(NT_DEVICE_OBJECT *device, NT_IRP *irp)
{
    (void)device;
    const NT_IO_STACK_LOCATION *stack = NtIrpCurrentStack(irp);
    NT_STATUS status = STATUS_INVALID_DEVICE_REQUEST;
    switch (stack->MajorFunction) {
    case NT_IRP_MJ_CREATE:
        status = stack->FileObject->FileName.Length ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
        break;
    case NT_IRP_MJ_CLEANUP:
    case NT_IRP_MJ_CLOSE:
        status = STATUS_SUCCESS;
        break;
    case NT_IRP_MJ_DEVICE_CONTROL:
        if (!identity_input(stack, irp->AssociatedIrp.SystemBuffer)) {
            status = STATUS_INVALID_PARAMETER;
            break;
        }
        if (stack->Parameters.DeviceIoControl.IoControlCode == NOVA_APPX_RETIRE_OWNER)
            status = retire_owner(irp->AssociatedIrp.SystemBuffer);
        else if (stack->Parameters.DeviceIoControl.IoControlCode == NOVA_APPX_QUARANTINE_STAGE)
            status = quarantine_stage(irp->AssociatedIrp.SystemBuffer);
        break;
    }
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    nt_IofCompleteRequest(irp, 0);
    return status;
}

void AppxDeploymentInit(void)
{
    static NT_WCHAR nt_path[] = u"\\Device\\NovaAppxDeployment";
    static NT_WCHAR dos_path[] = u"\\DosDevices\\NovaAppxDeployment";
    NT_UNICODE_STRING name = { sizeof(nt_path) - sizeof(NT_WCHAR), sizeof(nt_path), nt_path };
    NT_UNICODE_STRING link = { sizeof(dos_path) - sizeof(NT_WCHAR), sizeof(dos_path), dos_path };
    NT_DEVICE_OBJECT *device;
    g_appx_driver.Type = 4;
    g_appx_driver.Size = sizeof(g_appx_driver);
    if (!NT_SUCCESS(nt_IoCreateDevice(&g_appx_driver, 0, &name, NT_FILE_DEVICE_UNKNOWN, 0, true, &device))) {
        kprintf("[APPX] Could not register the deployment device\n");
        return;
    }
    if (!NT_SUCCESS(nt_IoCreateSymbolicLink(&link, &name))) {
        nt_IoDeleteDevice(device);
        kprintf("[APPX] Could not publish the deployment device name\n");
        return;
    }
    NtIoAddDriver(&g_appx_transport);
    g_appx_driver.MajorFunction[NT_IRP_MJ_CREATE] = appx_dispatch;
    g_appx_driver.MajorFunction[NT_IRP_MJ_CLEANUP] = appx_dispatch;
    g_appx_driver.MajorFunction[NT_IRP_MJ_CLOSE] = appx_dispatch;
    g_appx_driver.MajorFunction[NT_IRP_MJ_DEVICE_CONTROL] = appx_dispatch;
    device->Flags &= ~NT_DO_DEVICE_INITIALIZING;
}
