#include "dxgklegacy.h"
#include "ntapi.h"
#include "../lib/string.h"
#include "../mm/pmm.h"

NT_API UINT64 nt_RtlCmDecodeMemIoResource(const NT_CM_PARTIAL_RESOURCE_DESCRIPTOR *r, UINT64 *start);

bool DxgkLegacyResourceContains(const NT_CM_RESOURCE_LIST *resources, UINT64 phys, UINT64 bytes)
{
    if (!resources || resources->Count != 1 || !bytes) return false;
    const NT_CM_PARTIAL_RESOURCE_LIST *list = &resources->List[0].PartialResourceList;
    for (UINT32 i = 0; i < list->Count; i++) {
        const NT_CM_PARTIAL_RESOURCE_DESCRIPTOR *r = &list->PartialDescriptors[i];
        if ((r->Type != NT_CmResourceTypeMemory && r->Type != 7 /* MemoryLarge */) ||
            (r->Flags & 3) != NT_CM_RESOURCE_MEMORY_READ_WRITE)
            continue;
        UINT64 start;
        UINT64 length = nt_RtlCmDecodeMemIoResource(r, &start);
        if (phys >= start && bytes <= length && phys - start <= length - bytes)
            return true;
    }
    return false;
}

static UINT64 visible_base(const DXGK_SEGMENTDESCRIPTOR3 *d, const NT_CM_RESOURCE_LIST *resources,
                           bool firmware_uma)
{
    /* Only these placements can use the CPU-visible segment directly. */
    const UINT32 unsupported = DXGK_SEGMENT_APERTURE | DXGK_SEGMENT_AGP | DXGK_SEGMENT_BANKED |
                               DXGK_SEGMENT_POPULATED_FROM_SYSMEM | DXGK_SEGMENT_RESERVED_SYSMEM;
    const UINT64 cpu = d->CpuTranslatedAddress;
    if (!(d->Flags & DXGK_SEGMENT_CPU_VISIBLE) || (d->Flags & unsupported) ||
        !cpu || (cpu & (PAGE_SIZE - 1)) || cpu > UINT64_MAX - d->Size || !resources || resources->Count != 1)
        return 0;
    if (DxgkLegacyResourceContains(resources, cpu, d->Size)) return cpu;
    /* Apple MCP79 exposes the linear, preserved UMA segment in reserved
     * DRAM instead of describing that range in the function's PCI BARs. */
    if (firmware_uma && d->BaseAddress == 0 && (d->Flags & DXGK_SEGMENT_DIRECT_FLIP) &&
        cpu < (1ull << 32) && d->Size <= (1ull << 32) - cpu &&
        pmm_boot_reserved_span(cpu, d->Size))
        return cpu;
    return 0;
}

NT_STATUS DxgkLegacyReadMemory(DxgkLegacyMemory *mem, const DXGK_QUERYSEGMENTOUT3 *query,
                               const DXGK_SEGMENTDESCRIPTOR3 *desc, const NT_CM_RESOURCE_LIST *resources,
                               bool firmware_uma)
{
    if (mem->ranges) return NT_STATUS_INVALID_DEVICE_REQUEST;
    if (!query->NbSegment || query->NbSegment > DXGK_LEGACY_MAX_SEGMENTS ||
        query->PagingBufferSegmentId > query->NbSegment) return NT_STATUS_INVALID_PARAMETER;

    DxgkLegacyMemory found = {0};
    found.firmware_uma = firmware_uma;
    found.count = query->NbSegment;
    found.paging_segment = query->PagingBufferSegmentId;
    found.paging_size = query->PagingBufferSize;
    found.paging_private_size = query->PagingBufferPrivateDataSize;
    for (UINT32 i = 0; i < found.count; i++) {
        const DXGK_SEGMENTDESCRIPTOR3 *d = &desc[i];
        if (!d->Size || (d->Size & (PAGE_SIZE - 1)) ||
            d->BaseAddress > UINT64_MAX - d->Size || d->CommitLimit > d->Size)
            return NT_STATUS_INVALID_PARAMETER;
        UINT64 commit = (d->Flags & (DXGK_SEGMENT_APERTURE | DXGK_SEGMENT_AGP)) ? d->CommitLimit : d->Size;
        found.segments[i] = (DxgkLegacySegment){d->Size, commit, d->BaseAddress,
                                               visible_base(d, resources, firmware_uma), d->Flags};
    }
    *mem = found;
    return NT_STATUS_SUCCESS;
}

/* Return the end of the blocked area if it overlaps the proposed range. */
static UINT64 blocked_end(const DxgkLegacyMemory *mem, UINT64 start, UINT64 end)
{
    UINT64 skip = start;
    if (mem->post_size && mem->post_base <= UINT64_MAX - mem->post_size &&
        mem->post_base < end && start < mem->post_base + mem->post_size)
        skip = mem->post_base + mem->post_size;
    for (const DxgkLegacyRange *r = mem->ranges; r; r = r->next)
        if (r->cpu_phys < end && start < r->cpu_phys + r->size && r->cpu_phys + r->size > skip)
            skip = r->cpu_phys + r->size;
    return skip;
}

static bool reserve_segment(DxgkLegacyMemory *mem, UINT32 id, UINT64 size, UINT64 align, DxgkLegacyRange *range)
{
    const DxgkLegacySegment *s = &mem->segments[id - 1];
    if (!s->cpu_base) return false;
    if (s->flags & DXGK_SEGMENT_USE_64KB_PAGES) {
        const UINT64 granule = 0x10000;
        if (size > UINT64_MAX - (granule - 1)) return false;
        size = (size + granule - 1) & ~(granule - 1);
        if (align < granule) align = granule;
    }
    for (UINT64 offset = 0; size <= s->commit_limit && offset <= s->commit_limit - size;) {
        UINT64 start = s->cpu_base + offset;
        UINT64 skip = blocked_end(mem, start, start + size);
        if (skip == start) {
            *range = (DxgkLegacyRange){mem->ranges, offset, start, size, id};
            mem->ranges = range;
            return true;
        }
        UINT64 next = skip - s->cpu_base;
        if (next > UINT64_MAX - (align - 1)) break;
        offset = (next + align - 1) & ~(align - 1);
    }
    return false;
}

bool DxgkLegacyReserveVisible(DxgkLegacyMemory *mem, UINT32 set, UINT32 preferred, UINT64 size,
                              UINT64 alignment, DxgkLegacyRange *range)
{
    if (range->segment || !size || size > UINT64_MAX - (PAGE_SIZE - 1)) return false;
    if (alignment && (alignment & (alignment - 1))) return false;
    if (alignment < PAGE_SIZE) alignment = PAGE_SIZE;
    size = (size + PAGE_SIZE - 1) & ~(UINT64)(PAGE_SIZE - 1);
    if (preferred && preferred <= mem->count && (set & (1u << (preferred - 1))) &&
        reserve_segment(mem, preferred, size, alignment, range)) return true;
    for (UINT32 i = 0; i < mem->count; i++)
        if (i + 1 != preferred && (set & (1u << i)) &&
            reserve_segment(mem, i + 1, size, alignment, range)) return true;
    return false;
}

void DxgkLegacyRelease(DxgkLegacyMemory *mem, DxgkLegacyRange *range)
{
    DxgkLegacyRange **link = &mem->ranges;
    while (*link && *link != range) link = &(*link)->next;
    if (*link == range) {
        *link = range->next;
        memset(range, 0, sizeof(*range));
    }
}
