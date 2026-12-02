#include <stdint.h>
#include <stddef.h>
#include <elf64.h>
#include <vmm.h>
#include <pmm.h>

#define ELFCLASS64 2
#define ELFDATA2LSB 1
#define ET_EXEC 2
#define EM_X86_64 62
#define EV_CURRENT 1
#define PT_LOAD 1
#define PT_DYNAMIC 2
#define PT_INTERP 3
#define PT_TLS 7
#define PF_X 1
#define PF_W 2
#define PF_R 4
#define ELF_MAX_PROGRAM_HEADERS 128U
#define USER_MIN_ADDRESS 0x0000000000010000ULL
#define USER_MAX_ADDRESS 0x0000800000000000ULL

typedef struct __attribute__((packed)) {
    unsigned char ident[16];
    uint16_t type;
    uint16_t machine;
    uint32_t version;
    uint64_t entry;
    uint64_t phoff;
    uint64_t shoff;
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;
    uint16_t phnum;
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
} elf64_header_t;

typedef struct __attribute__((packed)) {
    uint32_t type;
    uint32_t flags;
    uint64_t offset;
    uint64_t vaddr;
    uint64_t paddr;
    uint64_t filesz;
    uint64_t memsz;
    uint64_t align;
} elf64_program_header_t;

static int range_in_file(uint64_t offset, uint64_t length, size_t file_size)
{
    return offset <= file_size && length <= (uint64_t)file_size - offset;
}

static int align_up(uint64_t value, uint64_t alignment, uint64_t *result)
{
    uint64_t remainder = value & (alignment - 1);
    uint64_t addition = remainder == 0 ? 0 : alignment - remainder;
    if (value > UINT64_MAX - addition) return 0;
    *result = value + addition;
    return 1;
}

static const elf64_program_header_t *program_header_at(
    const uint8_t *bytes, const elf64_header_t *header, uint16_t index)
{
    return (const elf64_program_header_t *)(const void *)(
        bytes + header->phoff + (uint64_t)index * header->phentsize);
}

static int validate_header(const uint8_t *bytes, size_t size,
                           const elf64_header_t **header_out)
{
    const elf64_header_t *header;
    uint64_t table_size;

    if (bytes == NULL || size < sizeof(elf64_header_t)) return 0;
    header = (const elf64_header_t *)(const void *)bytes;

    if (header->ident[0] != 0x7f || header->ident[1] != 'E' ||
        header->ident[2] != 'L' || header->ident[3] != 'F' ||
        header->ident[4] != ELFCLASS64 || header->ident[5] != ELFDATA2LSB ||
        header->ident[6] != EV_CURRENT || header->type != ET_EXEC ||
        header->machine != EM_X86_64 || header->version != EV_CURRENT ||
        header->ehsize != sizeof(elf64_header_t) ||
        header->phentsize < sizeof(elf64_program_header_t) ||
        header->phnum == 0 || header->phnum > ELF_MAX_PROGRAM_HEADERS)
        return 0;

    if ((uint64_t)header->phnum >
        UINT64_MAX / (uint64_t)header->phentsize)
        return 0;
    table_size = (uint64_t)header->phnum * header->phentsize;
    if (!range_in_file(header->phoff, table_size, size)) return 0;

    *header_out = header;
    return 1;
}

static int validate_segments(const uint8_t *bytes, size_t size,
                             const elf64_header_t *header,
                             uint64_t *minimum, uint64_t *maximum)
{
    int load_count = 0;
    int entry_is_executable = 0;
    uint64_t min_address = UINT64_MAX;
    uint64_t max_address = 0;

    for (uint16_t i = 0; i < header->phnum; ++i) {
        const elf64_program_header_t *ph =
            program_header_at(bytes, header, i);
        uint64_t end, page_start, page_end;

        /* Dynamic linking and TLS require runtime support not present yet. */
        if (ph->type == PT_DYNAMIC || ph->type == PT_INTERP ||
            ph->type == PT_TLS)
            return 0;
        if (ph->type != PT_LOAD) continue;
        if (ph->memsz == 0 || ph->filesz > ph->memsz ||
            !range_in_file(ph->offset, ph->filesz, size) ||
            ph->vaddr > UINT64_MAX - ph->memsz ||
            (ph->flags & ~(PF_R | PF_W | PF_X)) != 0 ||
            ((ph->flags & (PF_W | PF_X)) == (PF_W | PF_X)))
            return 0;

        if (ph->align > 1 &&
            ((ph->align & (ph->align - 1)) != 0 ||
             (ph->vaddr & (ph->align - 1)) !=
             (ph->offset & (ph->align - 1))))
            return 0;

        end = ph->vaddr + ph->memsz;
        if (ph->vaddr < USER_MIN_ADDRESS || end > USER_MAX_ADDRESS ||
            end <= ph->vaddr)
            return 0;

        page_start = ph->vaddr & ~(VMM_PAGE_SIZE - 1);
        if (!align_up(end, VMM_PAGE_SIZE, &page_end)) return 0;

        /* Reject page-level overlap to keep segment permissions unambiguous. */
        for (uint16_t j = 0; j < i; ++j) {
            const elf64_program_header_t *other =
                program_header_at(bytes, header, j);
            uint64_t other_end, other_page_end, other_page_start;
            if (other->type != PT_LOAD) continue;
            other_end = other->vaddr + other->memsz;
            other_page_start = other->vaddr & ~(VMM_PAGE_SIZE - 1);
            if (!align_up(other_end, VMM_PAGE_SIZE, &other_page_end))
                return 0;
            if (page_start < other_page_end &&
                other_page_start < page_end)
                return 0;
        }

        if ((ph->flags & PF_X) != 0 &&
            header->entry >= ph->vaddr && header->entry < end)
            entry_is_executable = 1;

        if (page_start < min_address) min_address = page_start;
        if (page_end > max_address) max_address = page_end;
        ++load_count;
    }

    if (load_count == 0 || !entry_is_executable) return 0;
    *minimum = min_address;
    *maximum = max_address;
    return 1;
}

static void rollback_segments(vmm_address_space_t *space,
                              const uint8_t *bytes,
                              const elf64_header_t *header)
{
    for (uint16_t i = 0; i < header->phnum; ++i) {
        const elf64_program_header_t *ph =
            program_header_at(bytes, header, i);
        uint64_t end, page_end;
        if (ph->type != PT_LOAD || ph->memsz == 0 ||
            ph->vaddr > UINT64_MAX - ph->memsz)
            continue;
        end = ph->vaddr + ph->memsz;
        if (!align_up(end, VMM_PAGE_SIZE, &page_end)) continue;

        for (uint64_t address = ph->vaddr & ~(VMM_PAGE_SIZE - 1);
             address < page_end; address += VMM_PAGE_SIZE) {
            uint64_t physical;
            if (vmm_translate_in(space, address, &physical)) {
                (void)vmm_unmap_page_in(space, address);
                (void)pmm_free_page(physical & ~(VMM_PAGE_SIZE - 1));
            }
        }
    }
}

int elf64_load(vmm_address_space_t *space, const void *image,
               size_t image_size, elf64_image_info_t *result)
{
    const uint8_t *bytes = (const uint8_t *)image;
    const elf64_header_t *header;
    uint64_t minimum, maximum;

    if (space == NULL || image == NULL || result == NULL ||
        !vmm_nx_supported() ||
        !validate_header(bytes, image_size, &header) ||
        !validate_segments(bytes, image_size, header, &minimum, &maximum))
        return 0;

    result->entry = 0;
    result->minimum_address = 0;
    result->maximum_address = 0;
    result->segment_count = 0;

    /* The destination must be empty throughout every segment's page range. */
    for (uint16_t i = 0; i < header->phnum; ++i) {
        const elf64_program_header_t *ph =
            program_header_at(bytes, header, i);
        uint64_t end, page_end;
        if (ph->type != PT_LOAD) continue;
        end = ph->vaddr + ph->memsz;
        if (!align_up(end, VMM_PAGE_SIZE, &page_end)) return 0;
        for (uint64_t address = ph->vaddr & ~(VMM_PAGE_SIZE - 1);
             address < page_end; address += VMM_PAGE_SIZE) {
            uint64_t ignored;
            if (vmm_translate_in(space, address, &ignored)) return 0;
        }
    }

    for (uint16_t i = 0; i < header->phnum; ++i) {
        const elf64_program_header_t *ph =
            program_header_at(bytes, header, i);
        uint64_t segment_end, page_end, flags;

        if (ph->type != PT_LOAD) continue;
        segment_end = ph->vaddr + ph->memsz;
        if (!align_up(segment_end, VMM_PAGE_SIZE, &page_end)) {
            rollback_segments(space, bytes, header);
            return 0;
        }

        flags = VMM_FLAG_PRESENT | VMM_FLAG_USER;
        if ((ph->flags & PF_W) != 0) flags |= VMM_FLAG_WRITABLE;
        if ((ph->flags & PF_X) == 0) flags |= VMM_FLAG_NO_EXECUTE;

        for (uint64_t address = ph->vaddr & ~(VMM_PAGE_SIZE - 1);
             address < page_end; address += VMM_PAGE_SIZE) {
            uint64_t physical = pmm_alloc_page();
            void *page;
            if (physical == 0 ||
                !vmm_map_page_in(space, address, physical, flags)) {
                if (physical != 0) (void)pmm_free_page(physical);
                rollback_segments(space, bytes, header);
                return 0;
            }
            page = pmm_phys_to_virt(physical);
            if (page == NULL) {
                rollback_segments(space, bytes, header);
                return 0;
            }
            for (size_t j = 0; j < VMM_PAGE_SIZE; ++j)
                ((uint8_t *)page)[j] = 0;
        }

        /* Copy file-backed bytes through the physical direct map. */
        for (uint64_t copied = 0; copied < ph->filesz;) {
            uint64_t virtual_address = ph->vaddr + copied;
            uint64_t physical;
            uint64_t in_page = virtual_address & (VMM_PAGE_SIZE - 1);
            uint64_t chunk = VMM_PAGE_SIZE - in_page;
            void *page;
            if (chunk > ph->filesz - copied)
                chunk = ph->filesz - copied;
            if (!vmm_translate_in(space, virtual_address, &physical)) {
                rollback_segments(space, bytes, header);
                return 0;
            }
            page = pmm_phys_to_virt(physical & ~(VMM_PAGE_SIZE - 1));
            if (page == NULL) {
                rollback_segments(space, bytes, header);
                return 0;
            }
            for (uint64_t j = 0; j < chunk; ++j)
                ((uint8_t *)page)[in_page + j] =
                    bytes[ph->offset + copied + j];
            copied += chunk;
        }
    }

    result->entry = header->entry;
    result->minimum_address = minimum;
    result->maximum_address = maximum;
    result->segment_count = 0;

    for (uint16_t i = 0; i < header->phnum; ++i) {
        const elf64_program_header_t *ph =
            program_header_at(bytes, header, i);
        uint64_t end, page_end;
        if (ph->type != PT_LOAD) continue;
        end = ph->vaddr + ph->memsz;
        if (!align_up(end, VMM_PAGE_SIZE, &page_end))
            return 0; /* Already validated; defensive consistency check. */
        result->segments[result->segment_count].start =
            ph->vaddr & ~(VMM_PAGE_SIZE - 1);
        result->segments[result->segment_count].end = page_end;
        ++result->segment_count;
    }
    return 1;
}
