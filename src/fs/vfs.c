#include <vfs.h>
#include <fat16.h>
#include <ata.h>

int vfs_init(void) { return ata_sector_count() != 0; }
int vfs_format(void) { return fat16_format(); }
int vfs_mount(void) { return fat16_mount(); }
int vfs_create(const char *name) { return fat16_create(name); }
int vfs_write(const char *name, const void *data, uint32_t size) { return fat16_write(name,data,size); }
int vfs_read(const char *name, void *buffer, uint32_t capacity, uint32_t *bytes_read) { return fat16_read(name,buffer,capacity,bytes_read); }
int vfs_exists(const char *name) { return fat16_exists(name); }

int vfs_self_test(void)
{
    static const char message[]="NobleDuck filesystem test: FAT16 read/write works.\n";
    char readback[sizeof(message)]; uint32_t count=0;
    if (!vfs_init()) return 0;
    if (!vfs_mount()) {
        if (!vfs_format() || !vfs_mount()) return 0;
    }
    if (!vfs_create("NOBLE.TXT")) return 0;
    if (!vfs_write("NOBLE.TXT",message,(uint32_t)sizeof(message))) return 0;
    if (!vfs_read("NOBLE.TXT",readback,sizeof(readback),&count)) return 0;
    if (count!=sizeof(message)) return 0;
    for (uint32_t i=0;i<sizeof(message);i++) if (readback[i]!=message[i]) return 0;
    return vfs_exists("NOBLE.TXT");
}
