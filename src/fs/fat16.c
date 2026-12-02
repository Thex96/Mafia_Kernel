#include <stdint.h>
#include <stddef.h>
#include <block_device.h>
#include <fat16.h>

#define SECTOR_SIZE 512U
#define FAT16_EOC 0xFFFFU
#define FAT16_MAX_CLUSTER 0xFFEFU
#define FAT_COUNT 2U
#define ATTR_READ_ONLY 0x01U
#define ATTR_HIDDEN 0x02U
#define ATTR_SYSTEM 0x04U
#define ATTR_VOLUME_ID 0x08U
#define ATTR_DIRECTORY 0x10U
#define ATTR_LONG_NAME 0x0FU
#define ATTR_ARCHIVE 0x20U

static uint8_t sector_buffer[SECTOR_SIZE];
static uint32_t volume_sectors, fat_start, sectors_per_fat;
static uint32_t root_start, root_sectors, data_start;
static uint32_t cluster_count, sectors_per_cluster;
static int mounted;

typedef struct { int is_root; uint16_t cluster; } directory_t;
typedef struct { uint32_t lba, offset; uint8_t bytes[32]; } dir_entry_t;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wr16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void wr32(uint8_t *p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static int read_sector(uint32_t lba, uint8_t *b) { return lba < volume_sectors && block_device_read(lba,b); }
static int write_sector(uint32_t lba, const uint8_t *b) { return lba < volume_sectors && block_device_write(lba,b); }

static int valid_short_name(const char *s, uint8_t out[11])
{
    size_t base=0, ext=0; int dot=0;
    if (!s || !*s) return 0;
    for (size_t j=0;j<11;j++) out[j]=' ';
    for (size_t i=0;s[i];i++) {
        unsigned char c=(unsigned char)s[i];
        if (c=='.') { if (dot || base==0) return 0; dot=1; continue; }
        if (c<=32 || c>=127 || c=='/' || c=='\\' || c==':' || c=='*' || c=='?' || c=='"' || c=='<' || c=='>' || c=='|' || c=='+') return 0;
        if (c>='a' && c<='z') c=(unsigned char)(c-'a'+'A');
        if (!dot) { if (base>=8) return 0; out[base++]=c; }
        else { if (ext>=3) return 0; out[8+ext++]=c; }
    }
    return base>0;
}

static int fat_get(uint16_t cluster, uint16_t *value)
{
    uint32_t byte=(uint32_t)cluster*2U;
    if (value==NULL || byte/SECTOR_SIZE>=sectors_per_fat) return 0;
    if (!read_sector(fat_start+byte/SECTOR_SIZE,sector_buffer)) return 0;
    *value=rd16(&sector_buffer[byte%SECTOR_SIZE]);
    return 1;
}

static int fat_set(uint16_t cluster, uint16_t value)
{
    uint32_t byte=(uint32_t)cluster*2U, off=byte%SECTOR_SIZE;
    uint32_t rel=byte/SECTOR_SIZE;
    if (rel>=sectors_per_fat) return 0;
    for (uint32_t f=0;f<FAT_COUNT;f++) {
        if (!read_sector(fat_start+f*sectors_per_fat+rel,sector_buffer)) return 0;
        wr16(&sector_buffer[off],value);
        if (!write_sector(fat_start+f*sectors_per_fat+rel,sector_buffer)) return 0;
    }
    return 1;
}

static uint32_t cluster_lba(uint16_t c)
{
    return data_start+((uint32_t)c-2U)*sectors_per_cluster;
}

static int valid_cluster(uint16_t c) { return c>=2U && (uint32_t)c<cluster_count+2U && c<=FAT16_MAX_CLUSTER; }

/* Compare fixed-width FAT 8.3 names without relying on hosted libc. */
static int short_name_equal(const uint8_t *entry_name, const uint8_t *wanted_name)
{
    for (size_t i = 0; i < 11U; ++i) {
        if (entry_name[i] != wanted_name[i]) return 0;
    }
    return 1;
}

static int allocate_cluster(uint16_t *out)
{
    if (!out) return 0;
    for (uint32_t c=2;c<cluster_count+2U && c<=FAT16_MAX_CLUSTER;c++) {
        uint16_t value;
        if (!fat_get((uint16_t)c,&value)) return 0;
        if (value==0) {
            if (!fat_set((uint16_t)c,FAT16_EOC)) return 0;
            *out=(uint16_t)c;
            return 1;
        }
    }
    return 0;
}

static int free_chain(uint16_t c)
{
    uint32_t guard=0;
    while (valid_cluster(c) && guard++<cluster_count) {
        uint16_t next;
        if (!fat_get(c,&next)) return 0;
        if (!fat_set(c,0)) return 0;
        if (next>=0xFFF8U) return 1;
        if (!valid_cluster(next)) return 0;
        c=next;
    }
    return 0;
}

static int dir_first_sector(const directory_t *dir, uint32_t index, uint32_t *lba)
{
    if (!dir || !lba) return 0;
    if (dir->is_root) {
        if (index>=root_sectors) return 0;
        *lba=root_start+index;
        return 1;
    }
    if (!valid_cluster(dir->cluster)) return 0;
    uint32_t sectors_to_skip=index;
    uint16_t c=dir->cluster;
    uint32_t guard=0;
    while (sectors_to_skip>=sectors_per_cluster) {
        sectors_to_skip-=sectors_per_cluster;
        uint16_t next;
        if (!fat_get(c,&next) || !valid_cluster(next) || guard++>=cluster_count) return 0;
        c=next;
    }
    *lba=cluster_lba(c)+sectors_to_skip;
    return 1;
}

static int dir_find(const directory_t *dir, const uint8_t name[11], dir_entry_t *found)
{
    uint32_t max_sectors=dir->is_root?root_sectors:cluster_count*sectors_per_cluster;
    for (uint32_t s=0;s<max_sectors;s++) {
        uint32_t lba;
        if (!dir_first_sector(dir,s,&lba)) return 0;
        if (!read_sector(lba,sector_buffer)) return 0;
        for (uint32_t off=0;off<SECTOR_SIZE;off+=32U) {
            uint8_t *e=&sector_buffer[off];
            if (e[0]==0x00) return 0;
            if (e[0]==0xE5 || e[11]==ATTR_LONG_NAME || (e[11]&ATTR_VOLUME_ID)) continue;
            if (short_name_equal(e,name)) {
                if (found) { found->lba=lba; found->offset=off; __builtin_memcpy(found->bytes,e,32); }
                return 1;
            }
        }
    }
    return 0;
}

static int dir_find_free(const directory_t *dir, uint32_t *lba_out, uint32_t *off_out)
{
    uint32_t max_sectors=dir->is_root?root_sectors:cluster_count*sectors_per_cluster;
    for (uint32_t s=0;s<max_sectors;s++) {
        uint32_t lba;
        if (!dir_first_sector(dir,s,&lba)) break;
        if (!read_sector(lba,sector_buffer)) return 0;
        for (uint32_t off=0;off<SECTOR_SIZE;off+=32U) {
            if (sector_buffer[off]==0x00 || sector_buffer[off]==0xE5) {
                *lba_out=lba; *off_out=off; return 1;
            }
        }
    }
    if (dir->is_root) return 0;
    uint16_t last=dir->cluster, next;
    for (uint32_t guard=0;guard<cluster_count;guard++) {
        if (!fat_get(last,&next)) return 0;
        if (next>=0xFFF8U) break;
        if (!valid_cluster(next)) return 0;
        last=next;
    }
    uint16_t added;
    if (!allocate_cluster(&added)) return 0;
    if (!fat_set(last,added)) { (void)free_chain(added); return 0; }
    for (uint32_t s=0;s<sectors_per_cluster;s++) {
        for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
        if (!write_sector(cluster_lba(added)+s,sector_buffer)) {
            (void)fat_set(last,FAT16_EOC);
            (void)free_chain(added);
            return 0;
        }
    }
    *lba_out=cluster_lba(added); *off_out=0;
    return 1;
}

static int dir_write_entry(const directory_t *dir, const uint8_t entry[32])
{
    uint32_t lba,off;
    if (!dir_find_free(dir,&lba,&off) || !read_sector(lba,sector_buffer)) return 0;
    __builtin_memcpy(&sector_buffer[off],entry,32);
    return write_sector(lba,sector_buffer);
}

static int path_parent(const char *path, directory_t *parent, uint8_t final_name[11])
{
    char segment[13]; size_t pos=0;
    directory_t current={1,0};
    if (!mounted || !path || !parent || !final_name) return 0;
    while (*path=='/') path++;
    if (!*path) return 0;
    for (;;) {
        size_t n=0;
        while (path[pos] && path[pos]!='/') {
            if (n>=12) return 0;
            segment[n++]=path[pos++];
        }
        segment[n]='\0';
        if (n==0) return 0;
        while (path[pos]=='/') pos++;
        if (path[pos]=='\0') {
            if (!valid_short_name(segment,final_name)) return 0;
            *parent=current;
            return 1;
        }
        if (segment[0]=='.' && segment[1]=='\0') { path+=pos; pos=0; continue; }
        if ((segment[0]=='.' && segment[1]=='.') || !valid_short_name(segment,final_name)) return 0;
        dir_entry_t entry;
        if (!dir_find(&current,final_name,&entry) || !(entry.bytes[11]&ATTR_DIRECTORY)) return 0;
        uint16_t child=rd16(&entry.bytes[26]);
        if (!valid_cluster(child)) return 0;
        current.is_root=0; current.cluster=child;
        path+=pos; pos=0;
    }
}

static int lookup_path(const char *path, directory_t *parent, uint8_t name[11], dir_entry_t *entry)
{
    if (!path_parent(path,parent,name)) return 0;
    return dir_find(parent,name,entry);
}

int fat16_format(void)
{
    uint64_t ds=block_device_sector_count();
    if (ds<8192U || ds>0x0FFFFFFFU) return 0;
    uint32_t sectors=(uint32_t)ds, spf=1, clusters=0;
    for (unsigned i=0;i<32;i++) {
        uint32_t overhead=1U+FAT_COUNT*spf+32U;
        if (overhead>=sectors) return 0;
        clusters=sectors-overhead;
        uint32_t need=((clusters+2U)*2U+SECTOR_SIZE-1U)/SECTOR_SIZE;
        if (need==spf) break;
        spf=need;
    }
    uint32_t root_secs=32U;
    if (clusters<4085U || clusters>=65525U || spf==0 || spf>0xFFFFU) return 0;
    for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
    sector_buffer[0]=0xEB; sector_buffer[1]=0x3C; sector_buffer[2]=0x90;
    __builtin_memcpy(&sector_buffer[3],"NOBLEDUK",8);
    wr16(&sector_buffer[11],512); sector_buffer[13]=1; wr16(&sector_buffer[14],1);
    sector_buffer[16]=2; wr16(&sector_buffer[17],512);
    wr16(&sector_buffer[19],(uint16_t)(sectors<=65535U?sectors:0));
    sector_buffer[21]=0xF8; wr16(&sector_buffer[22],(uint16_t)spf);
    wr16(&sector_buffer[24],63); wr16(&sector_buffer[26],16);
    wr32(&sector_buffer[28],0); wr32(&sector_buffer[32],sectors>65535U?sectors:0);
    sector_buffer[36]=0x80; sector_buffer[38]=0x29; wr32(&sector_buffer[39],0x4E444B31U);
    __builtin_memcpy(&sector_buffer[43],"NOBLE DUCK ",11);
    __builtin_memcpy(&sector_buffer[54],"FAT16   ",8);
    sector_buffer[510]=0x55; sector_buffer[511]=0xAA;
    if (!block_device_write(0,sector_buffer)) return 0;
    for (uint32_t f=0;f<FAT_COUNT;f++) for (uint32_t s=0;s<spf;s++) {
        for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
        if (s==0) { wr16(&sector_buffer[0],0xFFF8); wr16(&sector_buffer[2],0xFFFF); }
        if (!block_device_write(1U+f*spf+s,sector_buffer)) return 0;
    }
    for (uint32_t s=0;s<root_secs;s++) {
        for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
        if (!block_device_write(1U+FAT_COUNT*spf+s,sector_buffer)) return 0;
    }
    return 1;
}

int fat16_mount(void)
{
    mounted=0;
    uint64_t device_sectors=block_device_sector_count();
    if (device_sectors<8192U || device_sectors>0xFFFFFFFFULL || !block_device_read(0,sector_buffer)) return 0;
    if (sector_buffer[510]!=0x55 || sector_buffer[511]!=0xAA || rd16(&sector_buffer[11])!=512 || sector_buffer[21]<0xF0) return 0;
    uint32_t total=rd16(&sector_buffer[19]); if (!total) total=rd32(&sector_buffer[32]);
    uint32_t reserved=rd16(&sector_buffer[14]), fats=sector_buffer[16], roots=rd16(&sector_buffer[17]);
    uint32_t spc=sector_buffer[13], spf=rd16(&sector_buffer[22]);
    if (total<8192U || total>device_sectors || fats!=2 || reserved==0 || roots==0 || spf==0 ||
        spc==0 || spc>128U || (spc&(spc-1U))!=0) return 0;
    uint64_t root_bytes=(uint64_t)roots*32U;
    uint32_t root_secs=(uint32_t)((root_bytes+SECTOR_SIZE-1U)/SECTOR_SIZE);
    uint64_t first_data=(uint64_t)reserved+(uint64_t)fats*spf+root_secs;
    if (first_data>=total || first_data>0xFFFFFFFFULL) return 0;
    uint32_t clusters=(total-(uint32_t)first_data)/spc;
    uint64_t fat_entries=(uint64_t)spf*SECTOR_SIZE/2U;
    if (clusters<4085U || clusters>=65525U || (uint64_t)clusters+2U>fat_entries || clusters+2U>0xFFF0U) return 0;
    volume_sectors=total; fat_start=reserved; sectors_per_fat=spf;
    root_start=reserved+fats*spf; root_sectors=root_secs;
    data_start=(uint32_t)first_data; cluster_count=clusters; sectors_per_cluster=spc;
    mounted=1;
    /* Validate reserved FAT entries before allowing mutations. */
    uint16_t reserved0,reserved1,mirror0,mirror1;
    if (!fat_get(0,&reserved0) || !fat_get(1,&reserved1) ||
        !read_sector(fat_start+sectors_per_fat,sector_buffer)) { mounted=0; return 0; }
    mirror0=rd16(&sector_buffer[0]); mirror1=rd16(&sector_buffer[2]);
    if ((reserved0&0xFFF8U)!=0xFFF8U || reserved1<0xFFF8U ||
        mirror0!=reserved0 || mirror1!=reserved1) { mounted=0; return 0; }
    return 1;
}

int fat16_exists(const char *path)
{
    directory_t parent; uint8_t name[11]; dir_entry_t entry;
    return lookup_path(path,&parent,name,&entry);
}

int fat16_create(const char *path)
{
    directory_t parent; uint8_t name[11]; dir_entry_t existing; uint8_t entry[32];
    if (!path_parent(path,&parent,name)) return 0;
    if (dir_find(&parent,name,&existing)) return (existing.bytes[11]&ATTR_DIRECTORY)==0;
    for (size_t i=0;i<32;i++) entry[i]=0;
    __builtin_memcpy(entry,name,11); entry[11]=ATTR_ARCHIVE;
    return dir_write_entry(&parent,entry);
}

int fat16_mkdir(const char *path)
{
    directory_t parent; uint8_t name[11]; dir_entry_t existing; uint16_t cluster; uint8_t entry[32];
    if (!path_parent(path,&parent,name) || dir_find(&parent,name,&existing)) return 0;
    if (!allocate_cluster(&cluster)) return 0;
    for (uint32_t s=0;s<sectors_per_cluster;s++) {
        for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
        if (s==0) {
            __builtin_memset(&sector_buffer[0],0,32); __builtin_memcpy(&sector_buffer[0],".          ",11);
            sector_buffer[11]=ATTR_DIRECTORY; wr16(&sector_buffer[26],cluster);
            __builtin_memset(&sector_buffer[32],0,32); __builtin_memcpy(&sector_buffer[32],"..         ",11);
            sector_buffer[43]=ATTR_DIRECTORY; wr16(&sector_buffer[58],parent.is_root?0:parent.cluster);
        }
        if (!write_sector(cluster_lba(cluster)+s,sector_buffer)) { (void)free_chain(cluster); return 0; }
    }
    for (size_t i=0;i<32;i++) entry[i]=0;
    __builtin_memcpy(entry,name,11); entry[11]=ATTR_DIRECTORY; wr16(&entry[26],cluster);
    if (!dir_write_entry(&parent,entry)) { (void)free_chain(cluster); return 0; }
    return 1;
}

int fat16_write(const char *path, const void *data, uint32_t size)
{
    directory_t parent; uint8_t name[11]; dir_entry_t found; uint16_t old_first=0,new_first=0,previous=0;
    uint32_t remaining=size,offset=0;
    if (!path_parent(path,&parent,name) || (size && !data)) return 0;
    if (!dir_find(&parent,name,&found)) { if (!fat16_create(path) || !dir_find(&parent,name,&found)) return 0; }
    if (found.bytes[11]&ATTR_DIRECTORY || (found.bytes[11]&ATTR_READ_ONLY)) return 0;
    old_first=rd16(&found.bytes[26]);
    while (remaining) {
        uint16_t c;
        if (!allocate_cluster(&c)) { if (new_first) (void)free_chain(new_first); return 0; }
        if (previous && !fat_set(previous,c)) { (void)fat_set(c,0); if (new_first) (void)free_chain(new_first); return 0; }
        if (!new_first) new_first=c;
        previous=c;
        for (uint32_t s=0;s<sectors_per_cluster && remaining;s++) {
            uint32_t amount=remaining<SECTOR_SIZE?remaining:SECTOR_SIZE;
            for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
            const uint8_t *src=(const uint8_t *)data+offset;
            for (uint32_t i=0;i<amount;i++) sector_buffer[i]=src[i];
            if (!write_sector(cluster_lba(c)+s,sector_buffer)) { (void)free_chain(new_first); return 0; }
            remaining-=amount; offset+=amount;
        }
    }
    if (!read_sector(found.lba,sector_buffer)) { if (new_first) (void)free_chain(new_first); return 0; }
    wr16(&sector_buffer[found.offset+26],new_first); wr16(&sector_buffer[found.offset+20],0);
    wr32(&sector_buffer[found.offset+28],size);
    if (!write_sector(found.lba,sector_buffer)) { if (new_first) (void)free_chain(new_first); return 0; }
    if (old_first && !free_chain(old_first)) return 0;
    return 1;
}

int fat16_read(const char *path, void *buffer, uint32_t capacity, uint32_t *bytes_read)
{
    directory_t parent; uint8_t name[11]; dir_entry_t entry;
    if (bytes_read) *bytes_read=0;
    if (!lookup_path(path,&parent,name,&entry) || (entry.bytes[11]&ATTR_DIRECTORY) || !buffer) return 0;
    uint32_t size=rd32(&entry.bytes[28]); uint16_t c=rd16(&entry.bytes[26]);
    if (size>capacity || (size && !valid_cluster(c))) return 0;
    uint32_t copied=0,guard=0;
    while (copied<size) {
        if (!valid_cluster(c) || guard++>=cluster_count) return 0;
        for (uint32_t s=0;s<sectors_per_cluster && copied<size;s++) {
            if (!read_sector(cluster_lba(c)+s,sector_buffer)) return 0;
            uint32_t n=size-copied; if (n>SECTOR_SIZE) n=SECTOR_SIZE;
            uint8_t *dst=(uint8_t *)buffer+copied;
            for (uint32_t i=0;i<n;i++) dst[i]=sector_buffer[i];
            copied+=n;
        }
        if (copied<size) { uint16_t next; if (!fat_get(c,&next) || !valid_cluster(next)) return 0; c=next; }
    }
    if (bytes_read) *bytes_read=size;
    return 1;
}

int fat16_remove(const char *path)
{
    directory_t parent; uint8_t name[11]; dir_entry_t entry;
    if (!lookup_path(path,&parent,name,&entry) || (entry.bytes[11]&ATTR_DIRECTORY) || (entry.bytes[11]&ATTR_READ_ONLY)) return 0;
    uint16_t first=rd16(&entry.bytes[26]);
    if (!read_sector(entry.lba,sector_buffer)) return 0;
    sector_buffer[entry.offset]=0xE5;
    if (!write_sector(entry.lba,sector_buffer)) return 0;
    return first==0 || free_chain(first);
}

int fat16_list(const char *path, char *buffer, uint32_t capacity, uint32_t *bytes_written)
{
    directory_t dir={1,0}; uint8_t dummy[11]; dir_entry_t entry; uint32_t out=0;
    if (bytes_written) *bytes_written=0;
    if (!mounted || !buffer || capacity==0) return 0;
    if (path && *path && !(path[0]=='/' && path[1]=='\0')) {
        if (!path_parent(path,&dir,dummy) || !dir_find(&dir,dummy,&entry) || !(entry.bytes[11]&ATTR_DIRECTORY)) return 0;
        dir.is_root=0; dir.cluster=rd16(&entry.bytes[26]);
        if (!valid_cluster(dir.cluster)) return 0;
    }
    uint32_t max_sectors=dir.is_root?root_sectors:cluster_count*sectors_per_cluster;
    for (uint32_t s=0;s<max_sectors;s++) {
        uint32_t lba;
        if (!dir_first_sector(&dir,s,&lba)) break;
        if (!read_sector(lba,sector_buffer)) return 0;
        for (uint32_t off=0;off<SECTOR_SIZE;off+=32) {
            uint8_t *e=&sector_buffer[off];
            if (e[0]==0) { if (bytes_written) *bytes_written=out; return 1; }
            if (e[0]==0xE5 || e[11]==ATTR_LONG_NAME || (e[11]&ATTR_VOLUME_ID) || (e[11]&ATTR_HIDDEN) || (e[11]&ATTR_SYSTEM)) continue;
            if ((e[0]=='.' && (e[1]==' ' || e[1]=='.'))) continue;
            size_t base=8, ext=3;
            while (base && e[base-1]==' ') base--;
            while (ext && e[8+ext-1]==' ') ext--;
            size_t needed=base+(ext?1+ext:0)+1;
            if (needed>capacity-out) return 0;
            for (size_t i=0;i<base;i++) buffer[out++]=(char)e[i];
            if (ext) { buffer[out++]='.'; for (size_t i=0;i<ext;i++) buffer[out++]=(char)e[8+i]; }
            buffer[out++]='\n';
        }
    }
    if (bytes_written) *bytes_written=out;
    return 1;
}

int fat16_file_size(const char *path, uint32_t *size)
{
    directory_t parent; uint8_t name[11]; dir_entry_t entry;
    if (!size || !lookup_path(path,&parent,name,&entry) || (entry.bytes[11]&ATTR_DIRECTORY)) return 0;
    *size=rd32(&entry.bytes[28]); return 1;
}
