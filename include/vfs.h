#ifndef MAFIA_VFS_H
#define MAFIA_VFS_H

#include <stdint.h>
#include <stddef.h>

/* Minimal root-directory VFS backed by a FAT16 superfloppy volume. */
int vfs_init(void);
int vfs_format(void);
int vfs_mount(void);
int vfs_create(const char *name);
int vfs_write(const char *name, const void *data, uint32_t size);
int vfs_read(const char *name, void *buffer, uint32_t capacity, uint32_t *bytes_read);
int vfs_exists(const char *name);
int vfs_self_test(void);

#endif
