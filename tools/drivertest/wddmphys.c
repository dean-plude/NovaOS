/*
 * A WDDM 1.3 render fixture for QEMU EDU (1234:11e8). Render emits one
 * deterministic word into a pinned command buffer. EDU bus-master DMA
 * round-trips the word through its own scratch space and two real line
 * interrupts drive the completion fence.
 */
#include "wddmregister.h"

IMPORT void *ExAllocatePoolWithTag(int type, unsigned long long bytes, unsigned int tag);
IMPORT void ExFreePoolWithTag(void *p, unsigned int tag);

#define TAG_PHYS 0x79505757u
#define EDU_IDENT 0x00
#define EDU_IRQ_STAT 0x24
#define EDU_IRQ_ACK 0x64
#define EDU_DMA_SRC 0x80
#define EDU_DMA_DST 0x88
#define EDU_DMA_COUNT 0x90
#define EDU_DMA_CMD 0x98
#define EDU_DMA_START 1
#define EDU_DMA_TO_RAM 2
#define EDU_DMA_INTERRUPT 4
#define EDU_DMA_IRQ 0x100
#define EDU_BUFFER 0x40000
#define EDU_DMA_LIMIT ((1ull << 32) - 1)
#define FIXTURE_WORD 0xb01dfaceu
#define DMA_CAPACITY 4096

enum { IDLE, TO_EDU, TO_RAM };

typedef struct {
    DXGKRNL_INTERFACE cb;
    volatile unsigned char *regs;
    volatile unsigned int *word;
    unsigned long long dma;
    unsigned int fence, phase;
} PhysAdapter;

static void clear(void *ptr, unsigned long long bytes)
{
    for (unsigned char *p = ptr; bytes; bytes--) *p++ = 0;
}

static unsigned int read32(PhysAdapter *a, unsigned int reg) { return *(volatile unsigned int *)(a->regs + reg); }
static void write32(PhysAdapter *a, unsigned int reg, unsigned int value)
{
    *(volatile unsigned int *)(a->regs + reg) = value;
}

static void write64(PhysAdapter *a, unsigned int reg, unsigned long long value)
{
    *(volatile unsigned long long *)(a->regs + reg) = value;
}

static NT_API NT_STATUS phys_add(NT_DEVICE_OBJECT *pdo, void **context)
{
    (void)pdo;
    PhysAdapter *a = ExAllocatePoolWithTag(512 /* NonPagedPoolNx */, sizeof(*a), TAG_PHYS);
    if (!a) return NT_STATUS_NO_MEMORY;
    clear(a, sizeof(*a));
    *context = a;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS phys_start(void *context, DXGK_START_INFO *si, DXGKRNL_INTERFACE *cb,
                                   unsigned int *sources, unsigned int *children)
{
    (void)si;
    PhysAdapter *a = context;
    unsigned short id[2] = {0, 0};
    unsigned int got = 0;
    NT_STATUS st = cb->DxgkCbReadDeviceSpace(cb->DeviceHandle, DXGK_WHICHSPACE_CONFIG, id, 0, sizeof(id), &got);
    if (!NT_SUCCESS_(st) || got != sizeof(id) || id[0] != 0x1234 || id[1] != 0x11e8)
        return NT_STATUS_INVALID_PARAMETER;
    DXGK_DEVICE_INFO info;
    st = cb->DxgkCbGetDeviceInformation(cb->DeviceHandle, &info);
    if (!NT_SUCCESS_(st)) return st;
    const NT_CM_RESOURCE_LIST *res = info.TranslatedResourceList;
    if (!res || res->Count != 1) return NT_STATUS_INVALID_PARAMETER;
    const NT_CM_PARTIAL_RESOURCE_LIST *list = &res->List[0].PartialResourceList;
    for (unsigned int i = 0; i < list->Count; i++) {
        const NT_CM_PARTIAL_RESOURCE_DESCRIPTOR *r = &list->PartialDescriptors[i];
        if (r->Type != NT_CmResourceTypeMemory || r->u.Memory.Length < 0xa0) continue;
        void *va = 0;
        st = cb->DxgkCbMapMemory(cb->DeviceHandle, r->u.Memory.Start, 0xa0, 0, 0, 0, &va);
        if (!NT_SUCCESS_(st)) return st;
        a->regs = va;
        if ((read32(a, EDU_IDENT) & 0xffffu) != 0x00edu) {
            cb->DxgkCbUnmapMemory(cb->DeviceHandle, va);
            a->regs = 0;
            return NT_STATUS_INVALID_PARAMETER;
        }
        a->cb = *cb;
        *sources = *children = 0;
        return NT_STATUS_SUCCESS;
    }
    return NT_STATUS_NOT_SUPPORTED;
}

static NT_API NT_STATUS phys_stop(void *context)
{
    PhysAdapter *a = context;
    if (__atomic_load_n(&a->phase, __ATOMIC_ACQUIRE) != IDLE) return NT_STATUS_DEVICE_BUSY;
    if (a->regs) a->cb.DxgkCbUnmapMemory(a->cb.DeviceHandle, (void *)a->regs);
    a->regs = 0;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS phys_remove(void *context)
{
    ExFreePoolWithTag(context, TAG_PHYS);
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS phys_query(void *context, const DXGKARG_QUERYADAPTERINFO *query)
{
    (void)context;
    if (query->Type == DXGKQAITYPE_DRIVERCAPS) {
        unsigned int size = __builtin_offsetof(DXGK_DRIVERCAPS, InternalGpuVirtualAddressRangeStart);
        if (!query->pOutputData || query->OutputDataSize < size) return NT_STATUS_BUFFER_TOO_SMALL;
        DXGK_DRIVERCAPS *caps = query->pOutputData;
        clear(caps, size);
        caps->HighestAcceptableAddress = EDU_DMA_LIMIT;
        caps->WDDMVersion = 0x1300;
        caps->GpuEngineTopology.NbAsymetricProcessingNodes = 1;
        return NT_STATUS_SUCCESS;
    }
    if (query->Type != DXGKQAITYPE_QUERYSEGMENT3 || query->OutputDataSize < sizeof(DXGK_QUERYSEGMENTOUT3))
        return NT_STATUS_NOT_SUPPORTED;
    DXGK_QUERYSEGMENTOUT3 *out = query->pOutputData;
    if (out->pSegmentDescriptor) {
        if (out->NbSegment < 1) return NT_STATUS_BUFFER_TOO_SMALL;
        *out->pSegmentDescriptor = (DXGK_SEGMENTDESCRIPTOR3){
            .BaseAddress = EDU_BUFFER, .Size = DMA_CAPACITY, .CommitLimit = DMA_CAPACITY
        };
    }
    out->NbSegment = 1;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS phys_create_device(void *a, DXGKARG_CREATEDEVICE *d)
{
    d->hDevice = a;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS phys_destroy_device(void *d)
{
    (void)d;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS phys_create_context(void *device, DXGKARG_CREATECONTEXT *cc)
{
    if (cc->NodeOrdinal || cc->Flags) return NT_STATUS_INVALID_PARAMETER;
    cc->hContext = device;
    cc->ContextInfo.DmaBufferSize = DMA_CAPACITY;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS phys_create_allocation(void *a, DXGKARG_CREATEALLOCATION *arg)
{
    (void)a; (void)arg;
    return NT_STATUS_NOT_SUPPORTED;
}

static NT_API NT_STATUS phys_destroy_allocation(void *a, const DXGKARG_DESTROYALLOCATION *arg)
{
    (void)a; (void)arg;
    return NT_STATUS_NOT_SUPPORTED;
}

static NT_API NT_STATUS phys_open_allocation(void *d, const DXGKARG_OPENALLOCATION *arg)
{
    (void)d; (void)arg;
    return NT_STATUS_NOT_SUPPORTED;
}

static NT_API NT_STATUS phys_close_allocation(void *d, const DXGKARG_CLOSEALLOCATION *arg)
{
    (void)d; (void)arg;
    return NT_STATUS_NOT_SUPPORTED;
}

static NT_API NT_STATUS phys_render(void *context, DXGKARG_RENDER *arg)
{
    (void)context;
    if (arg->CommandLength != sizeof(unsigned int) || *(const unsigned int *)arg->pCommand != FIXTURE_WORD ||
        arg->DmaSize < sizeof(unsigned int) || arg->AllocationListSize || arg->PatchLocationListInSize || arg->DmaBufferSegmentId)
        return NT_STATUS_INVALID_PARAMETER;
    unsigned int *word = arg->pDmaBuffer;
    *word++ = FIXTURE_WORD;
    arg->pDmaBuffer = word;
    return NT_STATUS_SUCCESS;
}

static NT_API NT_STATUS phys_patch(void *context, const DXGKARG_PATCH *arg)
{
    PhysAdapter *a = context;
    if (arg->hContext != a || arg->Flags || arg->DmaBufferSegmentId || !arg->DmaBufferPhysicalAddress ||
        arg->DmaBufferPhysicalAddress > EDU_DMA_LIMIT - sizeof(unsigned int) || arg->DmaBufferSubmissionStartOffset ||
        arg->DmaBufferSubmissionEndOffset != sizeof(unsigned int) || arg->AllocationListSize ||
        arg->PatchLocationListSubmissionLength || !arg->SubmissionFenceId ||
        *(const unsigned int *)arg->pDmaBuffer != FIXTURE_WORD)
        return NT_STATUS_INVALID_PARAMETER;
    if (__atomic_load_n(&a->phase, __ATOMIC_ACQUIRE) != IDLE) return NT_STATUS_DEVICE_BUSY;
    a->word = arg->pDmaBuffer;
    a->dma = arg->DmaBufferPhysicalAddress;
    a->fence = arg->SubmissionFenceId;
    DbgPrint("wddmphys: patched 4 system DMA bytes for fence %u\n", a->fence);
    return NT_STATUS_SUCCESS;
}

static void transfer(PhysAdapter *a, unsigned int direction)
{
    write64(a, EDU_DMA_SRC, direction == TO_EDU ? a->dma : EDU_BUFFER);
    write64(a, EDU_DMA_DST, direction == TO_EDU ? EDU_BUFFER : a->dma);
    write64(a, EDU_DMA_COUNT, sizeof(unsigned int));
    __atomic_store_n(&a->phase, direction, __ATOMIC_RELEASE);
    write64(a, EDU_DMA_CMD, EDU_DMA_START | EDU_DMA_INTERRUPT | (direction == TO_RAM ? EDU_DMA_TO_RAM : 0));
}

static NT_API NT_STATUS phys_submit(void *context, const DXGKARG_SUBMITCOMMAND *arg)
{
    PhysAdapter *a = context;
    if (arg->hContext != a || arg->DmaBufferPhysicalAddress != a->dma || arg->SubmissionFenceId != a->fence ||
        arg->DmaBufferSegmentId || arg->NodeOrdinal || arg->Flags || !a->word)
        return NT_STATUS_INVALID_PARAMETER;
    transfer(a, TO_EDU);
    return NT_STATUS_SUCCESS;
}

static NT_API unsigned char phys_interrupt(void *context, unsigned int message)
{
    PhysAdapter *a = context;
    (void)message;
    if (!a->regs || !(read32(a, EDU_IRQ_STAT) & EDU_DMA_IRQ)) return 0;
    write32(a, EDU_IRQ_ACK, EDU_DMA_IRQ);
    unsigned int phase = __atomic_load_n(&a->phase, __ATOMIC_ACQUIRE);
    if (phase == TO_EDU) {
        *a->word = 0;                    /* only device-to-RAM DMA can put the word back */
        transfer(a, TO_RAM);
    } else if (phase == TO_RAM) {
        DXGKARGCB_NOTIFY_INTERRUPT_DATA notification = {0};
        if (*a->word == FIXTURE_WORD) {
            notification.InterruptType = DXGK_INTERRUPT_DMA_COMPLETED;
            notification.DmaCompleted.SubmissionFenceId = a->fence;
            DbgPrint("wddmphys: EDU bus-master DMA round trip verified at fence %u\n", a->fence);
        } else {
            notification.InterruptType = DXGK_INTERRUPT_DMA_FAULTED;
            notification.DmaFaulted.FaultedFenceId = a->fence;
            notification.DmaFaulted.Status = NT_STATUS_UNSUCCESSFUL;
        }
        a->word = 0;
        __atomic_store_n(&a->phase, IDLE, __ATOMIC_RELEASE);
        a->cb.DxgkCbNotifyInterrupt(a->cb.DeviceHandle, &notification);
        a->cb.DxgkCbQueueDpc(a->cb.DeviceHandle);
    }
    return 1;
}

static NT_API void phys_dpc(void *context)
{
    PhysAdapter *a = context;
    a->cb.DxgkCbNotifyDpc(a->cb.DeviceHandle);
}

NT_API NT_STATUS DriverEntry(NT_DRIVER_OBJECT *drv, NT_UNICODE_STRING *reg)
{
    DRIVER_INITIALIZATION_DATA init = {
        .Version = DXGKDDI_INTERFACE_VERSION_WDDM1_3,
        .DxgkDdiAddDevice = phys_add, .DxgkDdiStartDevice = phys_start,
        .DxgkDdiStopDevice = phys_stop, .DxgkDdiRemoveDevice = phys_remove,
        .DxgkDdiInterruptRoutine = phys_interrupt, .DxgkDdiDpcRoutine = phys_dpc,
        .DxgkDdiQueryAdapterInfo = phys_query,
        .DxgkDdiCreateDevice = phys_create_device, .DxgkDdiDestroyDevice = phys_destroy_device,
        .DxgkDdiCreateContext = phys_create_context, .DxgkDdiDestroyContext = phys_destroy_device,
        .DxgkDdiCreateAllocation = phys_create_allocation, .DxgkDdiDestroyAllocation = phys_destroy_allocation,
        .DxgkDdiOpenAllocation = phys_open_allocation, .DxgkDdiCloseAllocation = phys_close_allocation,
        .DxgkDdiRender = phys_render, .DxgkDdiPatch = phys_patch, .DxgkDdiSubmitCommand = phys_submit,
    };
    return initialize_miniport(drv, reg, IOCTL_VIDEO_DDI_FUNC_REGISTER, &init);
}
