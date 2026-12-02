#ifndef MAFIA_VFS_H
#define MAFIA_VFS_H
#include <stdint.h>
#include <stddef.h>

#define VFS_MAX_PATH 256U
#define VFS_MAX_IO 4096U

/* VFS currently mounts a validated FAT16 superfloppy block device at /. */
int vfs_init(void);
int vfs_format(void); /* Explicit destructive operation; never called by vfs_mount(). */
int vfs_mount(void);
int vfs_create(const char *path);
int vfs_mkdir(const char *path);
int vfs_write(const char *path, const void *data, uint32_t size);
int vfs_read(const char *path, void *buffer, uint32_t capacity, uint32_t *bytes_read);
int vfs_exists(const char *path);
int vfs_remove(const char *path);
int vfs_list(const char *path, char *buffer, uint32_t capacity, uint32_t *bytes_written);
int vfs_file_size(const char *path, uint32_t *size);
int vfs_self_test(void);
#endif
