#include <stdint.h>
#include <stddef.h>
#include <ata.h>
#include <fat16.h>

#define SECTOR_SIZE 512U
#define FAT16_EOC 0xFFFFU
#define FAT16_BAD 0xFFF7U
#define FAT16_RESERVED 0xFFF0U
#define FAT16_MAX_CLUSTER 0xFFEFU
#define ROOT_ENTRIES 512U
#define ROOT_SECTORS ((ROOT_ENTRIES * 32U) / SECTOR_SIZE)
#define FAT_COUNT 2U
#define ATTR_DIRECTORY 0x10U
#define ATTR_VOLUME_ID 0x08U

static uint8_t sector_buffer[SECTOR_SIZE];
static uint32_t total_sectors;
static uint32_t fat_start;
static uint32_t sectors_per_fat;
static uint32_t root_start;
static uint32_t data_start;
static uint32_t cluster_count;
static uint32_t sectors_per_cluster;
static int mounted;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wr16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void wr32(uint8_t *p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24); }

static int valid_name(const char *s, uint8_t out[11])
{
    size_t i=0, base=0, ext=0; int dot=0;
    if (!s || !*s) return 0;
    for (size_t j=0;j<11;j++) out[j]=' ';
    while (s[i]) {
        unsigned char c=(unsigned char)s[i++];
        if (c=='.') { if (dot || base==0) return 0; dot=1; continue; }
        if (c<=32 || c>=127 || c=='/' || c=='\\' || c==':' || c=='*' || c=='?' || c=='"' || c=='<' || c=='>' || c=='|') return 0;
        if (c>='a' && c<='z') c=(unsigned char)(c-'a'+'A');
        if (!dot) { if (base>=8) return 0; out[base++]=c; }
        else { if (ext>=3) return 0; out[8+ext++]=c; }
    }
    return base>0;
}

static int read_sector(uint32_t lba, uint8_t *b) { return ata_read_sector(lba,b); }
static int write_sector(uint32_t lba, const uint8_t *b) { return ata_write_sector(lba,b); }

/* Freestanding kernel helper: do not rely on a hosted libc memcmp(). */
static int bytes_equal(const uint8_t *a, const uint8_t *b, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

static int fat_get(uint16_t cluster, uint16_t *value)
{
    uint32_t byte=(uint32_t)cluster*2U, lba=fat_start+(byte/SECTOR_SIZE);
    if (!read_sector(lba,sector_buffer)) return 0;
    *value=rd16(&sector_buffer[byte%SECTOR_SIZE]); return 1;
}
static int fat_set(uint16_t cluster, uint16_t value)
{
    uint32_t byte=(uint32_t)cluster*2U, off=byte%SECTOR_SIZE;
    uint32_t lba=fat_start+(byte/SECTOR_SIZE);
    for (uint32_t f=0;f<FAT_COUNT;f++) {
        if (!read_sector(lba+f*sectors_per_fat,sector_buffer)) return 0;
        wr16(&sector_buffer[off],value);
        if (!write_sector(lba+f*sectors_per_fat,sector_buffer)) return 0;
    }
    return 1;
}
static uint32_t cluster_lba(uint16_t c) { return data_start+((uint32_t)c-2U)*sectors_per_cluster; }

static int find_entry(const uint8_t name[11], uint32_t *entry_lba, uint32_t *entry_off, uint8_t *entry_out)
{
    for (uint32_t s=0;s<ROOT_SECTORS;s++) {
        if (!read_sector(root_start+s,sector_buffer)) return 0;
        for (uint32_t o=0;o<SECTOR_SIZE;o+=32) {
            uint8_t *e=&sector_buffer[o];
            if (e[0]==0x00) return 0;
            if (e[0]!=0xE5 && !(e[11]&ATTR_VOLUME_ID) && !(e[11]&ATTR_DIRECTORY) &&
                bytes_equal(e,name,11)) {
                if (entry_lba) *entry_lba=root_start+s;
                if (entry_off) *entry_off=o;
                if (entry_out) __builtin_memcpy(entry_out,e,32);
                return 1;
            }
        }
    }
    return 0;
}
static int find_free_entry(uint32_t *lba, uint32_t *off)
{
    for (uint32_t s=0;s<ROOT_SECTORS;s++) {
        if (!read_sector(root_start+s,sector_buffer)) return 0;
        for (uint32_t o=0;o<SECTOR_SIZE;o+=32) {
            if (sector_buffer[o]==0x00 || sector_buffer[o]==0xE5) { *lba=root_start+s; *off=o; return 1; }
        }
    }
    return 0;
}
static int find_free_cluster(uint16_t *out)
{
    for (uint32_t c=2;c<cluster_count+2U && c<=FAT16_MAX_CLUSTER;c++) {
        uint16_t v; if (!fat_get((uint16_t)c,&v)) return 0;
        if (v==0) { *out=(uint16_t)c; return 1; }
    }
    return 0;
}
static int free_chain(uint16_t c)
{
    uint32_t guard=0;
    while (c>=2 && c<cluster_count+2U && guard++<cluster_count) {
        uint16_t next; if (!fat_get(c,&next)) return 0;
        if (!fat_set(c,0)) return 0;
        if (next>=0xFFF8U || next==0) return 1;
        if (next==FAT16_BAD || next>=FAT16_RESERVED) return 0;
        c=next;
    }
    return c==0;
}

int fat16_format(void)
{
    uint32_t sectors=ata_sector_count();
    if (sectors<8192U || sectors>0x0FFFFFFFU) return 0;
    uint32_t spf=1, clusters=0;
    for (unsigned i=0;i<16;i++) {
        uint32_t data=sectors-1U-FAT_COUNT*spf-ROOT_SECTORS;
        clusters=data;
        uint32_t need=((clusters+2U)*2U+SECTOR_SIZE-1U)/SECTOR_SIZE;
        if (need==spf) break;
        spf=need;
    }
    if (clusters<4085U || clusters>=65525U || spf>0xFFFFU) return 0;
    for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
    sector_buffer[0]=0xEB; sector_buffer[1]=0x3C; sector_buffer[2]=0x90;
    __builtin_memcpy(&sector_buffer[3],"NOBLEDUK",8);
    wr16(&sector_buffer[11],512); sector_buffer[13]=1;
    wr16(&sector_buffer[14],1); sector_buffer[16]=2;
    wr16(&sector_buffer[17],ROOT_ENTRIES); wr16(&sector_buffer[19],(uint16_t)(sectors<=65535U?sectors:0));
    sector_buffer[21]=0xF8; wr16(&sector_buffer[22],(uint16_t)spf);
    wr16(&sector_buffer[24],63); wr16(&sector_buffer[26],16);
    wr32(&sector_buffer[28],0); wr32(&sector_buffer[32],sectors>65535U?sectors:0);
    sector_buffer[36]=0x80; sector_buffer[38]=0x29; wr32(&sector_buffer[39],0x4E444B31U);
    __builtin_memcpy(&sector_buffer[43],"NOBLE DUCK ",11);
    __builtin_memcpy(&sector_buffer[54],"FAT16   ",8);
    sector_buffer[510]=0x55; sector_buffer[511]=0xAA;
    if (!write_sector(0,sector_buffer)) return 0;
    /* Initialize both FAT copies; data clusters are treated as free by the zeroed FAT. */
    for (uint32_t f=0;f<FAT_COUNT;f++) {
        for (uint32_t s=0;s<spf;s++) {
            for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
            if (s==0) { wr16(&sector_buffer[0],0xFFF8); wr16(&sector_buffer[2],0xFFFF); }
            if (!write_sector(1U+f*spf+s,sector_buffer)) return 0;
        }
    }
    for (uint32_t s=0;s<ROOT_SECTORS;s++) {
        for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
        if (!write_sector(1U+FAT_COUNT*spf+s,sector_buffer)) return 0;
    }
    return 1;
}

int fat16_mount(void)
{
    if (!read_sector(0,sector_buffer)) return 0;
    if (sector_buffer[510]!=0x55 || sector_buffer[511]!=0xAA || rd16(&sector_buffer[11])!=512) return 0;
    uint32_t total=rd16(&sector_buffer[19]); if (!total) total=rd32(&sector_buffer[32]);
    uint32_t reserved=rd16(&sector_buffer[14]), fats=sector_buffer[16], root_entries=rd16(&sector_buffer[17]);
    uint32_t spc=sector_buffer[13], spf=rd16(&sector_buffer[22]);
    if (fats!=2 || reserved==0 || root_entries==0 || spc==0 || (spc&(spc-1U)) || spf==0 || total>ata_sector_count() || total<8192U) return 0;
    uint32_t root_secs=(root_entries*32U+SECTOR_SIZE-1U)/SECTOR_SIZE;
    uint32_t first_data=reserved+fats*spf+root_secs;
    if (first_data>=total) return 0;
    uint32_t clusters=(total-first_data)/spc;
    if (clusters<4085U || clusters>=65525U) return 0;
    total_sectors=total; fat_start=reserved; sectors_per_fat=spf;
    root_start=reserved+fats*spf; data_start=first_data;
    cluster_count=clusters; sectors_per_cluster=spc; mounted=1;
    return 1;
}

int fat16_create(const char *filename)
{
    uint8_t name[11], entry[32]; uint32_t lba,off;
    if (!mounted || !valid_name(filename,name)) return 0;
    if (find_entry(name,NULL,NULL,NULL)) return 1;
    if (!find_free_entry(&lba,&off) || !read_sector(lba,sector_buffer)) return 0;
    for (size_t i=0;i<32;i++) entry[i]=0;
    __builtin_memcpy(entry,name,11); entry[11]=0x20;
    __builtin_memcpy(&sector_buffer[off],entry,32);
    return write_sector(lba,sector_buffer);
}

int fat16_write(const char *filename, const void *data, uint32_t size)
{
    uint8_t name[11], entry[32]; uint32_t elba,eoff;
    if (!mounted || !valid_name(filename,name) || (size && !data)) return 0;
    if (!find_entry(name,&elba,&eoff,entry)) { if (!fat16_create(filename) || !find_entry(name,&elba,&eoff,entry)) return 0; }
    uint16_t old=rd16(&entry[26]);
    if (old && !free_chain(old)) return 0;
    if (!read_sector(elba,sector_buffer)) return 0;
    wr16(&sector_buffer[eoff+26],0); wr16(&sector_buffer[eoff+20],0); wr32(&sector_buffer[eoff+28],0);
    if (!write_sector(elba,sector_buffer)) return 0;
    if (size==0) return 1;
    uint32_t remaining=size, offset=0; uint16_t first=0,prev=0;
    while (remaining) {
        uint16_t c; if (!find_free_cluster(&c)) { if (first) free_chain(first); return 0; }
        if (!fat_set(c,FAT16_EOC)) { if (first) free_chain(first); return 0; }
        if (prev && !fat_set(prev,c)) { if (first) free_chain(first); return 0; }
        if (!first) first=c;
        prev=c;
        for (uint32_t sec=0;sec<sectors_per_cluster;sec++) {
            for (size_t i=0;i<SECTOR_SIZE;i++) sector_buffer[i]=0;
            uint32_t n=remaining<SECTOR_SIZE?remaining:SECTOR_SIZE;
            const uint8_t *src=(const uint8_t *)data+offset;
            for (uint32_t i=0;i<n;i++) sector_buffer[i]=src[i];
            if (!write_sector(cluster_lba(c)+sec,sector_buffer)) { free_chain(first); return 0; }
            offset+=n; remaining-=n; if (!remaining) break;
        }
    }
    if (!read_sector(elba,sector_buffer)) { free_chain(first); return 0; }
    wr16(&sector_buffer[eoff+26],first); wr32(&sector_buffer[eoff+28],size);
    if (!write_sector(elba,sector_buffer)) { free_chain(first); return 0; }
    return 1;
}

int fat16_read(const char *filename, void *buffer, uint32_t capacity, uint32_t *bytes_read)
{
    uint8_t name[11], entry[32];
    if (bytes_read) *bytes_read=0;
    if (!mounted || !valid_name(filename,name) || !buffer) return 0;
    if (!find_entry(name,NULL,NULL,entry)) return 0;
    uint32_t size=rd32(&entry[28]); uint16_t c=rd16(&entry[26]);
    if (size>capacity) return 0;
    uint32_t copied=0, guard=0;
    while (copied<size) {
        if (c<2 || c>=cluster_count+2U || guard++>=cluster_count) return 0;
        for (uint32_t s=0;s<sectors_per_cluster && copied<size;s++) {
            if (!read_sector(cluster_lba(c)+s,sector_buffer)) return 0;
            uint32_t n=size-copied; if (n>SECTOR_SIZE) n=SECTOR_SIZE;
            uint8_t *dst=(uint8_t *)buffer+copied;
            for (uint32_t i=0;i<n;i++) dst[i]=sector_buffer[i];
            copied+=n;
        }
        if (copied<size) {
            uint16_t next; if (!fat_get(c,&next) || next<2 || next>=0xFFF0U) return 0;
            c=next;
        }
    }
    if (bytes_read) *bytes_read=size;
    return 1;
}

int fat16_exists(const char *filename)
{
    uint8_t name[11]; return mounted && valid_name(filename,name) && find_entry(name,NULL,NULL,NULL);
}
