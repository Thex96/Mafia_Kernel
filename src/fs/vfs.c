#include <vfs.h>
#include <fat16.h>
#include <block_device.h>

#define VFS_TEST_SECTOR_SIZE 512U

static uint16_t vfs_test_rd16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static void vfs_test_wr16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static int vfs_corruption_self_test(void)
{
    static const char test_path[] = "/BADCHAIN.BIN";
    static uint8_t payload[700];
    uint8_t boot[VFS_TEST_SECTOR_SIZE], original_boot[VFS_TEST_SECTOR_SIZE];
    uint8_t fat_sector[VFS_TEST_SECTOR_SIZE], original_fat_sector[VFS_TEST_SECTOR_SIZE];
    uint8_t directory_sector[VFS_TEST_SECTOR_SIZE], readback[sizeof(payload)];
    uint8_t name[11] = {'B','A','D','C','H','A','I','N','B','I','N'};
    uint32_t root_start, root_sectors, fat_start, fat_sector_index, fat_offset;
    uint32_t found_lba = 0;
    uint32_t modified_fat_lba = 0;
    uint16_t first_cluster = 0;
    int file_created = 0, fat_modified = 0, ok = 0;

    if (!block_device_read(0, original_boot)) return 0;
    for (size_t i = 0; i < sizeof(boot); ++i) boot[i] = original_boot[i];

    /* Invalid BPB geometry must fail mount; restoring it must remount cleanly. */
    boot[11] = 0x00;
    boot[12] = 0x04; /* 1024 bytes per sector is unsupported. */
    if (!block_device_write(0, boot)) return 0;
    if (vfs_mount()) goto restore_boot_failure;
    if (!block_device_write(0, original_boot)) goto restore_boot_failure;
    if (!vfs_mount()) return 0;
    for (size_t i = 0; i < sizeof(boot); ++i) boot[i] = original_boot[i];

    for (size_t i = 0; i < sizeof(payload); ++i)
        payload[i] = (uint8_t)((i * 37U) ^ 0x5AU);
    if (!vfs_write(test_path, payload, sizeof(payload))) goto cleanup;
    file_created = 1;

    fat_start = vfs_test_rd16(&boot[14]);
    root_start = fat_start + (uint32_t)boot[16] * vfs_test_rd16(&boot[22]);
    root_sectors = ((uint32_t)vfs_test_rd16(&boot[17]) * 32U + 511U) / 512U;
    for (uint32_t sector = 0; sector < root_sectors && !found_lba; ++sector) {
        if (!block_device_read(root_start + sector, directory_sector)) goto cleanup;
        for (uint32_t offset = 0; offset < VFS_TEST_SECTOR_SIZE; offset += 32U) {
            uint8_t *entry = &directory_sector[offset];
            if (entry[0] == 0x00) break;
            if (entry[0] == 0xE5) continue;
            size_t i;
            for (i = 0; i < sizeof(name); ++i)
                if (entry[i] != name[i]) break;
            if (i == sizeof(name)) {
                first_cluster = vfs_test_rd16(&entry[26]);
                found_lba = root_start + sector;
                break;
            }
        }
    }
    (void)found_lba;
    if (first_cluster < 2U) goto cleanup;

    fat_sector_index = ((uint32_t)first_cluster * 2U) / VFS_TEST_SECTOR_SIZE;
    fat_offset = ((uint32_t)first_cluster * 2U) % VFS_TEST_SECTOR_SIZE;
    if (!block_device_read(fat_start + fat_sector_index, original_fat_sector)) goto cleanup;
    for (size_t i = 0; i < sizeof(fat_sector); ++i) fat_sector[i] = original_fat_sector[i];
    modified_fat_lba = fat_start + fat_sector_index;
    {
        uint16_t original_next = vfs_test_rd16(&fat_sector[fat_offset]);
        vfs_test_wr16(&fat_sector[fat_offset], 0xFFF7U); /* FAT bad-cluster marker. */
        if (!block_device_write(fat_start + fat_sector_index, fat_sector)) goto cleanup;
        fat_modified = 1;

        /* A file whose chain terminates in a bad marker must fail safely. */
        if (vfs_read(test_path, readback, sizeof(readback), NULL)) goto cleanup;

        vfs_test_wr16(&fat_sector[fat_offset], original_next);
        if (!block_device_write(fat_start + fat_sector_index, fat_sector)) goto cleanup;
        fat_modified = 0;
    }
    if (!vfs_read(test_path, readback, sizeof(readback), NULL)) goto cleanup;
    for (size_t i = 0; i < sizeof(payload); ++i)
        if (payload[i] != readback[i]) goto cleanup;
    if (!vfs_remove(test_path)) goto cleanup;
    file_created = 0;
    ok = 1;

cleanup:
    if (fat_modified && modified_fat_lba != 0)
        (void)block_device_write(modified_fat_lba, original_fat_sector);
    if (file_created) (void)vfs_remove(test_path);
    return ok;

restore_boot_failure:
    (void)block_device_write(0, original_boot);
    (void)vfs_mount();
    return 0;
}

int vfs_init(void) { return block_device_register_ata(); }
int vfs_format(void) { return fat16_format(); }
int vfs_mount(void) { return fat16_mount(); }
int vfs_create(const char *path) { return fat16_create(path); }
int vfs_mkdir(const char *path) { return fat16_mkdir(path); }
int vfs_write(const char *path, const void *data, uint32_t size) { return fat16_write(path,data,size); }
int vfs_read(const char *path, void *buffer, uint32_t capacity, uint32_t *bytes_read) { return fat16_read(path,buffer,capacity,bytes_read); }
int vfs_exists(const char *path) { return fat16_exists(path); }
int vfs_remove(const char *path) { return fat16_remove(path); }
int vfs_list(const char *path, char *buffer, uint32_t capacity, uint32_t *bytes_written) { return fat16_list(path,buffer,capacity,bytes_written); }
int vfs_file_size(const char *path, uint32_t *size) { return fat16_file_size(path,size); }

int vfs_self_test(void)
{
    static const char message[]="FAT16 filesystem test: read/write works.\n";
    static const char nested[]="Nested directory test passed.\n";
    static uint8_t large_source[1300];
    uint8_t large_readback[1300];
    char readback[sizeof(message)], listing[256];
    uint32_t count=0, listed=0, file_size=0;

    if (!vfs_init()) return 0;
    /* This is the disposable build/ata-test.img attached by `make run`.
       Formatting is explicit test-fixture setup, never a mount fallback. */
    if (!vfs_mount()) {
        if (!vfs_format() || !vfs_mount()) return 0;
    }
    if (!vfs_mkdir("/TESTDIR") && !vfs_exists("/TESTDIR")) return 0;
    if (!vfs_mkdir("/TESTDIR/SUBDIR") && !vfs_exists("/TESTDIR/SUBDIR")) return 0;
    if (!vfs_create("/NOBLE.TXT")) return 0;
    if (!vfs_write("/NOBLE.TXT",message,(uint32_t)sizeof(message))) return 0;
    if (!vfs_read("/NOBLE.TXT",readback,sizeof(readback),&count)) return 0;
    if (count!=sizeof(message)) return 0;
    for (uint32_t i=0;i<sizeof(message);i++) if (readback[i]!=message[i]) return 0;
    if (!vfs_write("/TESTDIR/SUBDIR/INNER.TXT",nested,(uint32_t)sizeof(nested))) return 0;
    if (!vfs_read("/TESTDIR/SUBDIR/INNER.TXT",readback,sizeof(readback),&count) || count!=sizeof(nested)) return 0;
    for (uint32_t i=0;i<sizeof(nested);i++) if (readback[i]!=nested[i]) return 0;
    if (!vfs_file_size("/TESTDIR/SUBDIR/INNER.TXT",&file_size) || file_size!=sizeof(nested)) return 0;
    for (uint32_t i=0;i<sizeof(large_source);i++) large_source[i]=(uint8_t)((i*29U)^0xA7U);
    if (!vfs_write("/TESTDIR/SUBDIR/LARGE.BIN",large_source,sizeof(large_source))) return 0;
    if (!vfs_read("/TESTDIR/SUBDIR/LARGE.BIN",large_readback,sizeof(large_readback),&count) || count!=sizeof(large_source)) return 0;
    for (uint32_t i=0;i<sizeof(large_source);i++) if (large_source[i]!=large_readback[i]) return 0;
    if (!vfs_list("/",listing,sizeof(listing),&listed) || listed==0) return 0;
    if (!vfs_list("/TESTDIR/SUBDIR",listing,sizeof(listing),&listed) || listed==0) return 0;
    if (!vfs_exists("/NOBLE.TXT") || !vfs_exists("/TESTDIR/SUBDIR/INNER.TXT")) return 0;
    if (vfs_create("/../ESCAPE.TXT")) return 0;
    if (!vfs_remove("/TESTDIR/SUBDIR/INNER.TXT") || vfs_exists("/TESTDIR/SUBDIR/INNER.TXT")) return 0;
    if (!vfs_remove("/TESTDIR/SUBDIR/LARGE.BIN") || vfs_exists("/TESTDIR/SUBDIR/LARGE.BIN")) return 0;
    if (!vfs_corruption_self_test()) return 0;
    return 1;
}
