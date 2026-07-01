#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <stdint.h>

typedef uint32_t u32;

#define INODE_BLOCKS     20
#define MAX_BLOCK_SIZE   1024
#define TOTAL_GROUPS     64
#define GROUP_SIZE       64

static char *group_bitmap;
static int   bitmap_size;
static FILE *disk_fp;

typedef struct {
    u32  magic;
    u32  total_blocks;
    u32  inode_start;
    u32  inode_blocks;
    u32  group_info_block;
    char _pad[4096 - 20];
} __attribute__((packed)) Superblock;

typedef struct {
    u32 group_no;
    u32 start_block;
    u32 end_block;
    u32 next_block;
    u32 next_group;
} __attribute__((packed)) GroupInfo;

typedef struct {
    u32        total_groups;
    GroupInfo *groups[TOTAL_GROUPS];
    char      *bitmap;
    u32        first_free_group;
} __attribute__((packed)) GroupBlock;

typedef struct {
    int inumber;
    int start_group;
    int total_blocks;
    int valid;
} Inode;

typedef struct {
    Inode inodes[1024];
} __attribute__((packed)) InodeBlock;

typedef struct {
    union {
        GroupInfo ginfo;
        char      raw[sizeof(GroupInfo)];
    };
    char data[4096 - sizeof(GroupInfo)];
} __attribute__((packed)) DataBlock;

typedef struct {
    InodeBlock *inode_blocks[INODE_BLOCKS];
    Superblock  sb;
    GroupBlock  gb;
    DataBlock  *data_blocks;
} __attribute__((packed)) Disk;

typedef struct {
    char buf[MAX_BLOCK_SIZE];
    int  len;
} ReadBuffer;

/* ---------- forward declarations ---------- */
static void mark_group_used(char *bitmap, int group_no);
static int  find_group(GroupBlock *gb, int blocks_needed);
static int  alloc_inode(InodeBlock *ib);
static void write_file_data(int group_no, int blocks_needed, const char *content, int size);

/* ------------------------------------------ */

static void mark_group_used(char *bitmap, int group_no) {
    bitmap[group_no / 8] |= (1 << (group_no % 8));
    fseek(disk_fp, sizeof(Superblock), SEEK_SET);
    fwrite(bitmap, bitmap_size, 1, disk_fp);
}

static int find_group(GroupBlock *gb, int blocks_needed) {
    for (int i = 0; i < TOTAL_GROUPS; i++) {
        GroupInfo *g = gb->groups[i];
        int available = g->end_block - g->next_block + 1;
        if (blocks_needed <= available)
            return i;
    }
    return -1;
}

static int alloc_inode(InodeBlock *ib) {
    srand((unsigned)time(NULL));
    int n;
    do {
        n = rand() % 1024;
    } while (ib->inodes[n].valid);
    return n;
}

static void write_file_data(int group_no, int blocks_needed, const char *content, int size) {
    int remaining = size, offset = 0;
    for (int i = 0; i < blocks_needed; i++) {
        int block_idx = group_no * GROUP_SIZE + i;
        int chunk = (remaining > MAX_BLOCK_SIZE) ? MAX_BLOCK_SIZE : remaining;
        long pos = sizeof(Superblock) + bitmap_size + sizeof(GroupBlock)
                   + (long)block_idx * sizeof(DataBlock);
        fseek(disk_fp, pos, SEEK_SET);
        fwrite(content + offset, 1, chunk, disk_fp);
        remaining -= chunk;
        offset    += chunk;
    }
}

void create_file(Disk *disk, InodeBlock *ib, int size, const char *content) {
    int blocks_needed = (size + MAX_BLOCK_SIZE - 1) / MAX_BLOCK_SIZE;
    int gno = find_group(&disk->gb, blocks_needed);
    if (gno == -1) { puts("No suitable group found"); return; }

    GroupInfo *g = disk->gb.groups[gno];
    int available = g->end_block - g->next_block + 1;
    if (blocks_needed > available) { puts("Not enough space in group"); return; }

    int inum = alloc_inode(ib);
    ib->inodes[inum].inumber      = inum;
    ib->inodes[inum].start_group  = gno;
    ib->inodes[inum].total_blocks = blocks_needed;
    ib->inodes[inum].valid        = 1;

    mark_group_used(disk->gb.bitmap, gno);

    int leftover = available - blocks_needed;
    if (leftover > 0) {
        GroupInfo *next = disk->gb.groups[gno + 1];
        next->start_block = g->next_block + blocks_needed;
        next->next_block  = next->start_block;
        g->end_block      = g->next_block + blocks_needed - 1;
    } else {
        g->next_group = -1;
    }
    g->next_block = -1;

    write_file_data(gno, blocks_needed, content, size);
    printf("File created — inode: %d, group: %d\n", inum, gno);
}

void update_file(Disk *disk, InodeBlock *ib, int size, const char *content, int inum) {
    int blocks_needed = (size + MAX_BLOCK_SIZE - 1) / MAX_BLOCK_SIZE;
    int gno = find_group(&disk->gb, blocks_needed);
    if (gno == -1) { puts("No suitable group found"); return; }

    GroupInfo *g = disk->gb.groups[gno];
    int available = g->end_block - g->next_block + 1;
    if (blocks_needed > available) { puts("Not enough space in group"); return; }

    ib->inodes[inum].total_blocks += blocks_needed;
    ib->inodes[inum].start_group   = gno;

    mark_group_used(disk->gb.bitmap, gno);

    int leftover = available - blocks_needed;
    if (leftover > 0) {
        GroupInfo *next = disk->gb.groups[gno + 1];
        next->start_block = g->next_block + blocks_needed;
        next->next_block  = next->start_block;
        g->end_block      = next->start_block + blocks_needed - 1;
    } else {
        g->next_group = -1;
    }
    g->next_block = -1;

    write_file_data(gno, blocks_needed, content, size);
    printf("File updated — inode: %d, group: %d\n", inum, gno);
}

void read_file(int inum, ReadBuffer *out) {
    InodeBlock ib;
    fseek(disk_fp, sizeof(Superblock) + sizeof(GroupBlock) + bitmap_size, SEEK_SET);
    fread(&ib, sizeof(InodeBlock), 1, disk_fp);

    Inode *node = &ib.inodes[inum];
    if (!node->valid) { puts("Invalid inode"); return; }

    out->len = node->total_blocks * MAX_BLOCK_SIZE;
    long pos = sizeof(Superblock) + sizeof(GroupBlock) + sizeof(InodeBlock)
               + (long)node->start_group * sizeof(DataBlock);
    fseek(disk_fp, pos, SEEK_SET);
    fread(out->buf, 1, out->len, disk_fp);
}

void init_disk(const char *path) {
    disk_fp = fopen(path, "wb+");
    if (!disk_fp) { puts("Failed to create disk image"); exit(1); }

    Superblock sb = {0};
    sb.magic            = 0xDEADBEEF;
    sb.total_blocks     = 1024;
    sb.inode_start      = sizeof(Superblock) + sizeof(GroupBlock);
    sb.inode_blocks     = INODE_BLOCKS;
    sb.group_info_block = sizeof(Superblock);
    fwrite(&sb, sizeof(Superblock), 1, disk_fp);

    bitmap_size  = (TOTAL_GROUPS + 7) / 8;
    group_bitmap = calloc(bitmap_size, 1);

    GroupBlock gb = {0};
    for (int i = 0; i < TOTAL_GROUPS; i++) {
        GroupInfo *g = calloc(1, sizeof(GroupInfo));
        g->group_no    = i;
        g->start_block = i * GROUP_SIZE;
        g->end_block   = g->start_block + GROUP_SIZE - 1;
        g->next_block  = g->start_block;
        g->next_group  = (i == TOTAL_GROUPS - 1) ? -1 : i + 1;
        gb.groups[i]   = g;
    }
    gb.bitmap           = group_bitmap;
    gb.first_free_group = 0;

    fwrite(&gb,           sizeof(GroupBlock), 1, disk_fp);
    fwrite(group_bitmap,  bitmap_size,        1, disk_fp);

    InodeBlock ib = {0};
    fwrite(&ib, sizeof(InodeBlock), 1, disk_fp);

    DataBlock *blocks = calloc(1024, sizeof(DataBlock));
    fwrite(blocks, 1024 * sizeof(DataBlock), 1, disk_fp);
    free(blocks);

    fclose(disk_fp);
    puts("Disk image initialised");
}

int main(void) {
    const char *path = "disk.img";
    init_disk(path);

    disk_fp = fopen(path, "rb+");
    if (!disk_fp) { puts("Failed to open disk image"); return 1; }

    Disk      disk  = {0};
    InodeBlock ib   = {0};
    fseek(disk_fp, sizeof(Superblock) + bitmap_size + sizeof(GroupBlock), SEEK_SET);
    fread(&ib, sizeof(InodeBlock), 1, disk_fp);

    char content[2048];
    memset(content, 'A', sizeof(content));
    create_file(&disk, &ib, 2048, content);

    ReadBuffer rb = {0};
    read_file(0, &rb);
    printf("Read %d bytes: %.*s\n", rb.len, rb.len, rb.buf);

    char update[1024];
    memset(update, 'B', sizeof(update));
    update_file(&disk, &ib, 1024, update, 0);

    free(group_bitmap);
    fclose(disk_fp);
    return 0;
}
