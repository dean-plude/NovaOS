/*
 * A WDDM 1.3 full miniport fixture for QEMU's standard VGA. The same
 * output and VidPN model as wddmdod, but Bochs scans out a shared primary
 * allocated by the host inside BAR 0. No display-only present callback.
 */
#define NOVA_TEST_WDDM_PRIMARY
#include "wddmdod.c"

#define PRIMARY_TOKEN 0x7dc344ddu
#define DISPI_NOCLEARMEM 0x80

typedef struct {
    Mode mode;
    unsigned int pitch;
} Primary;

typedef struct {
    Dod display;
    const Primary *committed, *active;
    unsigned long long offset;
} WddmPrimary;

static NT_API NT_STATUS primary_add(NT_DEVICE_OBJECT *pdo, void **context)
{
    if (!pdo || !context) return NT_STATUS_INVALID_PARAMETER;
    WddmPrimary *a = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*a), TAG_DOD);
    if (!a) return NT_STATUS_NO_MEMORY;
    mzero(a, sizeof(*a));
    a->display.pdo = pdo;
    a->display.power_of_two_pitch = 1;    /* every permitted primary offset is a whole DISPI row */
    *context = a;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS primary_adapter_info(void *context, const DXGKARG_QUERYADAPTERINFO *query)
{
    Dod *d = context;
    if (query->Type == DXGKQAITYPE_DRIVERCAPS) {
        unsigned int size = __builtin_offsetof(DXGK_DRIVERCAPS, InternalGpuVirtualAddressRangeStart);
        if (!query->pOutputData || query->OutputDataSize < size) return NT_STATUS_BUFFER_TOO_SMALL;
        DXGK_DRIVERCAPS *caps = query->pOutputData;
        mzero(caps, size);
        caps->HighestAcceptableAddress = ~0ull;
        caps->WDDMVersion = 0x1300;
        return NT_STATUS_SUCCESS;
    }
    if (query->Type != DXGKQAITYPE_QUERYSEGMENT3 || query->OutputDataSize < sizeof(DXGK_QUERYSEGMENTOUT3))
        return NT_STATUS_NOT_SUPPORTED;
    DXGK_QUERYSEGMENTOUT3 *out = query->pOutputData;
    if (out->pSegmentDescriptor) {
        if (out->NbSegment < 1) return NT_STATUS_BUFFER_TOO_SMALL;
        *out->pSegmentDescriptor = (DXGK_SEGMENTDESCRIPTOR3){
            .Flags = DXGK_SEGMENT_CPU_VISIBLE,
            .CpuTranslatedAddress = d->fb_phys,
            .Size = d->vram,
            .CommitLimit = d->vram
        };
    }
    out->NbSegment = 1;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS primary_get_data(void *context, DXGKARG_STANDARD_PRIMARY *arg)
{
    Dod *d = context;
    if (!arg || arg->StandardAllocationType != DXGK_STANDARD_SHARED_PRIMARY || !arg->pCreateSharedPrimarySurfaceData)
        return NT_STATUS_NOT_SUPPORTED;
    const DXGK_SHARED_PRIMARY_DATA *surface = arg->pCreateSharedPrimarySurfaceData;
    if (surface->VidPnSourceId || find_mode(d, surface->Width, surface->Height) < 0 ||
        (surface->Format != D3DDDIFMT_X8R8G8B8 && surface->Format != D3DDDIFMT_A8R8G8B8))
        return NT_STATUS_INVALID_PARAMETER;
    if (arg->pAllocationPrivateDriverData) {
        if (arg->AllocationPrivateDriverDataSize < sizeof(Primary)) return NT_STATUS_BUFFER_TOO_SMALL;
        Primary *p = arg->pAllocationPrivateDriverData;
        *p = (Primary){{surface->Width, surface->Height}, source_pitch(d, surface->Width)};
    }
    arg->AllocationPrivateDriverDataSize = sizeof(Primary);
    arg->ResourcePrivateDriverDataSize = 0;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS primary_create(void *context, DXGKARG_CREATEALLOCATION *arg)
{
    Dod *d = context;
    if (!arg || arg->NumAllocations != 1 || !arg->pAllocationInfo || arg->Flags)
        return NT_STATUS_INVALID_PARAMETER;
    DXGK_ALLOCATIONINFO *ai = arg->pAllocationInfo;
    const Primary *p = ai->pPrivateDriverData;
    if (!p || ai->PrivateDriverDataSize != sizeof(*p) || find_mode(d, p->mode.w, p->mode.h) < 0 ||
        p->pitch != source_pitch(d, p->mode.w)) return NT_STATUS_INVALID_PARAMETER;
    Primary *allocation = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*allocation), TAG_DOD);
    if (!allocation) return NT_STATUS_NO_MEMORY;
    *allocation = *p;
    ai->hAllocation = allocation;
    ai->Size = (unsigned long long)p->pitch * p->mode.h;
    ai->Alignment = p->pitch;
    ai->SupportedReadSegmentSet = ai->SupportedWriteSegmentSet = 1;
    ai->PreferredSegment = 1;
    ai->Flags = 1;                        /* CpuVisible */
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS primary_destroy(void *context, const DXGKARG_DESTROYALLOCATION *arg)
{
    WddmPrimary *a = context;
    if (!arg || arg->NumAllocations != 1 || !arg->pAllocationList || !arg->pAllocationList[0])
        return NT_STATUS_INVALID_PARAMETER;
    void *p = arg->pAllocationList[0];
    if (p == a->active) {
        /* SourceAddress planted this marker in the new VRAM range. A
         * full initial presentation by the host must overwrite it. */
        const volatile unsigned int *pixel = (const volatile unsigned int *)(a->display.fb + a->offset);
        DbgPrint("wddmprimary: desktop pixels %s primary offset %llx\n",
                 *pixel == PRIMARY_TOKEN ? "did not reach" : "reached", a->offset);
        a->active = 0;
    }
    if (p == a->committed) a->committed = 0;
    ExFreePoolWithTag(p, TAG_DOD);
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS primary_commit(void *context, const DXGKARG_COMMITVIDPN *arg)
{
    WddmPrimary *a = context;
    Dod *d = &a->display;
    const Primary *p = arg ? arg->hPrimaryAllocation : 0;
    if (!p || arg->AffectedVidPnSourceId || !arg->hFunctionalVidPn) return NT_STATUS_INVALID_PARAMETER;
    const DXGK_VIDPN_INTERFACE *vi;
    NT_STATUS st = d->cb.DxgkCbQueryVidPnInterface(arg->hFunctionalVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vi);
    if (!NT_SUCCESS_(st)) return st;
    int mode = pinned_source(d, vi, arg->hFunctionalVidPn, 0);
    if (mode < 0 || p->mode.w != d->modes[mode].w || p->mode.h != d->modes[mode].h)
        return NT_STATUS_INVALID_PARAMETER;
    a->committed = p;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS primary_address(void *context, const DXGKARG_LEGACY_SOURCE_ADDRESS *arg)
{
    WddmPrimary *a = context;
    Dod *d = &a->display;
    const Primary *p = arg ? arg->hAllocation : 0;
    if (!p || p != a->committed || arg->VidPnSourceId || arg->PrimarySegment != 1 || arg->ContextCount ||
        arg->Flags != DXGK_SOURCE_ADDRESS_MODE_CHANGE || !arg->PrimaryAddress || arg->PrimaryAddress % p->pitch ||
        arg->PrimaryAddress >= d->vram || (unsigned long long)p->pitch * p->mode.h > d->vram - arg->PrimaryAddress)
        return NT_STATUS_INVALID_PARAMETER;
    unsigned int y = (unsigned int)(arg->PrimaryAddress / p->pitch);
    dispi_write(d, DISPI_ENABLE, 0);
    dispi_write(d, DISPI_BPP, 32);
    dispi_write(d, DISPI_XRES, (unsigned short)p->mode.w);
    dispi_write(d, DISPI_YRES, (unsigned short)p->mode.h);
    dispi_write(d, DISPI_ENABLE, DISPI_ENABLED | DISPI_LFB_ENABLED | DISPI_NOCLEARMEM);
    dispi_write(d, DISPI_VIRT_WIDTH, (unsigned short)(p->pitch / 4));
    dispi_write(d, DISPI_X_OFFSET, 0);
    dispi_write(d, DISPI_Y_OFFSET, (unsigned short)y);
    if (dispi_read(d, DISPI_Y_OFFSET) != y) return NT_STATUS_UNSUCCESSFUL;
    d->cur = p->mode;
    a->active = p;
    a->offset = arg->PrimaryAddress;
    *(volatile unsigned int *)(d->fb + a->offset) = PRIMARY_TOKEN;
    DbgPrint("wddmprimary: scanout %ux%u pitch %u offset %llx\n", d->cur.w, d->cur.h, p->pitch, a->offset);
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS primary_stop_release(void *context, D3DDDI_VIDEO_PRESENT_TARGET_ID target,
                                             DXGK_DISPLAY_INFORMATION *info)
{
    WddmPrimary *a = context;
    if (a->display.started) program(&a->display, a->display.cur);
    return dod_stop_release(context, target, info);
}

static NT_API NT_STATUS no_render_device(void *a, DXGKARG_CREATEDEVICE *d)
{
    (void)a; (void)d;
    return NT_STATUS_NOT_SUPPORTED;
}

static NT_API NT_STATUS no_render_destroy(void *d)
{
    (void)d;
    return NT_STATUS_NOT_SUPPORTED;
}

static NT_API NT_STATUS no_render_open(void *d, const DXGKARG_OPENALLOCATION *a)
{
    (void)d; (void)a;
    return NT_STATUS_NOT_SUPPORTED;
}

static NT_API NT_STATUS no_render_close(void *d, const DXGKARG_CLOSEALLOCATION *a)
{
    (void)d; (void)a;
    return NT_STATUS_NOT_SUPPORTED;
}

NT_API NT_STATUS DriverEntry(NT_DRIVER_OBJECT *drv, NT_UNICODE_STRING *reg)
{
    DRIVER_INITIALIZATION_DATA init = {
        .Version = DXGKDDI_INTERFACE_VERSION_WDDM1_3,
        .DxgkDdiAddDevice = primary_add,
        .DxgkDdiStartDevice = dod_start_device,
        .DxgkDdiStopDevice = dod_stop_device,
        .DxgkDdiRemoveDevice = dod_remove_device,
        .DxgkDdiQueryChildRelations = dod_child_relations,
        .DxgkDdiQueryChildStatus = dod_child_status,
        .DxgkDdiQueryDeviceDescriptor = dod_device_descriptor,
        .DxgkDdiUnload = dod_unload,
        .DxgkDdiQueryAdapterInfo = primary_adapter_info,
        .DxgkDdiCreateDevice = no_render_device,
        .DxgkDdiDestroyDevice = no_render_destroy,
        .DxgkDdiCreateAllocation = primary_create,
        .DxgkDdiDestroyAllocation = primary_destroy,
        .DxgkDdiGetStandardAllocationDriverData = primary_get_data,
        .DxgkDdiOpenAllocation = no_render_open,
        .DxgkDdiCloseAllocation = no_render_close,
        .DxgkDdiIsSupportedVidPn = dod_is_supported,
        .DxgkDdiEnumVidPnCofuncModality = dod_enum_cofunc,
        .DxgkDdiSetVidPnSourceAddress = primary_address,
        .DxgkDdiSetVidPnSourceVisibility = dod_visibility,
        .DxgkDdiCommitVidPn = primary_commit,
        .DxgkDdiStopDeviceAndReleasePostDisplayOwnership = primary_stop_release,
    };
    return initialize_miniport(drv, reg, IOCTL_VIDEO_DDI_FUNC_REGISTER, &init);
}
