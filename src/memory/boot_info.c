#include <stdint.h>
#include <stddef.h>
#include <boot_info.h>
#include <boot_info_internal.h>

static boot_memory_region_t memory_regions[BOOT_INFO_MAX_MEMORY_REGIONS];
static size_t memory_region_count;
static uint64_t hhdm_offset;
static uint64_t kernel_physical_base;
static uint64_t kernel_virtual_base;
static uint64_t kernel_physical_end;
static boot_framebuffer_info_t framebuffer;
static int initialized;

static int is_canonical(uint64_t address)
{
    uint64_t upper = address >> 48;
    return ((address & (1ULL << 47)) == 0) ? upper == 0 : upper == 0xffff;
}

int boot_info_publish(const boot_info_snapshot_t *snapshot)
{
    if (initialized || snapshot == NULL ||
        snapshot->memory_regions == NULL ||
        snapshot->memory_region_count == 0 ||
        snapshot->memory_region_count > BOOT_INFO_MAX_MEMORY_REGIONS ||
        snapshot->hhdm_offset == 0 ||
        !is_canonical(snapshot->hhdm_offset) ||
        snapshot->kernel_physical_end <= snapshot->kernel_physical_base ||
        !is_canonical(snapshot->kernel_virtual_base))
        return 0;

    for (size_t i = 0; i < snapshot->memory_region_count; ++i) {
        const boot_memory_region_t *region = &snapshot->memory_regions[i];

        if (region->length == 0 ||
            region->length > UINT64_MAX - region->base ||
            region->type < BOOT_MEMORY_USABLE ||
            region->type > BOOT_MEMORY_UNKNOWN)
            return 0;

        if (i != 0) {
            const boot_memory_region_t *previous =
                &snapshot->memory_regions[i - 1];
            uint64_t previous_end = previous->base + previous->length;
            if (region->base < previous_end)
                return 0;
        }
    }

    if (snapshot->framebuffer.available) {
        const boot_framebuffer_info_t *fb = &snapshot->framebuffer;
        if (fb->address == NULL || fb->width == 0 || fb->height == 0 ||
            fb->pitch == 0 || fb->size == 0 ||
            fb->height > UINT64_MAX / fb->pitch ||
            fb->size != fb->pitch * fb->height ||
            (fb->bpp != 24 && fb->bpp != 32))
            return 0;
    }

    for (size_t i = 0; i < snapshot->memory_region_count; ++i)
        memory_regions[i] = snapshot->memory_regions[i];

    memory_region_count = snapshot->memory_region_count;
    hhdm_offset = snapshot->hhdm_offset;
    kernel_physical_base = snapshot->kernel_physical_base;
    kernel_virtual_base = snapshot->kernel_virtual_base;
    kernel_physical_end = snapshot->kernel_physical_end;
    framebuffer = snapshot->framebuffer;
    initialized = 1;
    return 1;
}

uint64_t boot_info_hhdm_offset(void) { return hhdm_offset; }
uint64_t boot_info_kernel_physical_base(void) { return kernel_physical_base; }
uint64_t boot_info_kernel_virtual_base(void) { return kernel_virtual_base; }
uint64_t boot_info_kernel_physical_end(void) { return kernel_physical_end; }
size_t boot_info_memory_region_count(void) { return memory_region_count; }

const boot_memory_region_t *boot_info_memory_regions(void)
{
    return initialized ? memory_regions : NULL;
}

const boot_framebuffer_info_t *boot_info_framebuffer(void)
{
    return initialized && framebuffer.available ? &framebuffer : NULL;
}

int boot_info_is_initialized(void) { return initialized; }
