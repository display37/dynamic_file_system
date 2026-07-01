# Dynamic File System

A custom file system implementation in C that uses **flexible block groups** to eliminate internal fragmentation.

## Concept

Traditional file systems allocate fixed-size blocks and maintain pointers to scattered blocks for large files. This implementation instead allocates a **contiguous group** sized exactly to the file, removing the need to track individual block pointers across groups.

## Layout

At initialization, the disk is divided into 64 groups of 64 blocks each:

```
+----------+----------+----------+----------+ .... +----------+
|  G1(64)  |  G2(64)  |  G3(64)  |  G4(64)  | .... | G64(64)  |
+----------+----------+----------+----------+ .... +----------+
```

When a file occupying 34 blocks is written to G1, the leftover 30 blocks are merged into G2:

```
+----------+------------+----------+----------+ .... +----------+
|  G1(34)  |  G2(94)    |  G3(64)  |  G4(64)  | .... | G64(64)  |
+----------+------------+----------+----------+ .... +----------+
```

## Updating Files

When a file needs to be updated and its current group has no room, a **first-fit** algorithm selects the next available group and the inode's `next_group` pointer is updated — handling external fragmentation gracefully.

Example state after several allocations:

```
+----------+----------+----------+----------+ .... +----------+
|  G1(34)  |  G2(60)  |  G3(64)  |  G4(33)  | .... | G64(64)  |
+----------+----------+----------+----------+ .... +----------+
```

To update the file in G1, a new group is allocated and the group pointer is updated to point to it.

## Structure

| Component     | Description                              |
|---------------|------------------------------------------|
| `superblock`  | Disk metadata (magic number, block count)|
| `group_info`  | Per-group start/end/next block pointers  |
| `inode`       | Maps file to its starting group          |
| `Data_block`  | 4096-byte data unit                      |

## Build

```bash
make
```

## Usage

```bash
./ffs_simulation
```

This creates a `disk.img`, writes a sample file, reads it back, and appends an update.

## Notes

- This is a simulation — the file system runs on a disk image file, not a real block device.
- Mounting is not yet supported.
- Similar in spirit to FAT and ext, but with dynamic group sizing.
