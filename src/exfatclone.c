/**
 * exfatclone.c - part of Partclone project
 *
 * Copyright (c) 2007~ Thomas Tsai <thomas at nchc org tw>
 *
 * read exfat super block and bitmap
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <fcntl.h>
#include <unistd.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "exfat/exfat.h"

#include "partclone.h"
#include "exfatclone.h"
#include "progress.h"
#include "fs_common.h"

#define EXFAT_SECTOR_SIZE(sb) (1 << (sb).sector_bits)

struct exfat ef;

/*
 * Sectors per partclone block.
 *
 * Stock partclone.exfat used one block per sector, so a 2 TB volume needed a
 * 466 MiB used-block bitmap per process.  Nothing in exFAT is allocated in
 * pieces smaller than a cluster, and everything before the cluster heap is
 * marked used anyway (exfat_find_used_sectors() always starts at sector 0),
 * so a block may be as large as a cluster as long as block edges land on
 * cluster edges.  That holds when the block size divides both the cluster
 * size and the heap's byte offset.  Every used range is then a whole
 * number of blocks, and the image covers exactly the bytes it did before.
 *
 * Returns the largest power of two, at most one cluster and at most
 * DEFAULT_BUFFER_SIZE bytes, that divides the heap's start sector.  Returns 1
 * (the stock one-block-per-sector layout) when the heap does not fit inside
 * sector_count, because then a used cluster could fall past the last block.
 * The caller must have mounted the volume, which validated sector_bits and
 * spc_bits (sector_bits >= 9, sector_bits + spc_bits <= 25).
 */
static uint32_t sectors_per_block(const struct exfat_super_block* sb)
{
    const uint32_t heap = le32_to_cpu(sb->cluster_sector_start);
    const uint64_t heap_end = heap + ((uint64_t)le32_to_cpu(sb->cluster_count) << sb->spc_bits);
    uint32_t spb = (uint32_t)1 << sb->spc_bits;

    if (heap_end > le64_to_cpu(sb->sector_count))
	return 1;
    while (spb > 1 && ((spb << sb->sector_bits) > DEFAULT_BUFFER_SIZE || heap % spb != 0))
	spb >>= 1;
    return spb;
}

/// open device
static void fs_open(char* device){
    log_mesg(2, 0, 0, fs_opt.debug, "%s: exfat_mount\n", __FILE__); 
    if (exfat_mount(&ef, device, "ro") != 0)
	log_mesg(0, 1, 1, fs_opt.debug, "%s: File system exfat open fail\n", __FILE__);
    log_mesg(2, 0, 0, fs_opt.debug, "%s: exfat_mount done\n", __FILE__);
}

/// close device
static void fs_close(){

    log_mesg(2, 0, 0, fs_opt.debug, "%s: exfat_umount\n", __FILE__); 
    exfat_unmount(&ef);
    log_mesg(2, 0, 0, fs_opt.debug, "%s: exfat_umount done\n", __FILE__);
}

void read_bitmap(char* device, file_system_info fs_info, unsigned long* bitmap, int pui)
{
    off_t a = 0, b = 0;
    off_t block = 0, last = 0;
    uint32_t spb;
    int start = 0;
    int bit_size = 1;

    pc_init_bitmap(bitmap, 0x00, fs_info.totalblock);

    fs_open(device);
    /// exfat_find_used_sectors() works in sectors; the bitmap is in blocks
    spb = fs_info.block_size >> ef.sb->sector_bits;
    if (spb == 0)
	spb = 1;
    /// init progress
    progress_bar   prog;	/// progress_bar structure defined in progress.h
    progress_init(&prog, start, fs_info.totalblock, fs_info.totalblock, BITMAP, bit_size);
    pc_init_bitmap(bitmap, 0x00, fs_info.totalblock);

    while (exfat_find_used_sectors(&ef, &a, &b) == 0){
        log_mesg(2, 0, 0, fs_opt.debug, "%s: exfat_mount done\n", __FILE__);
	last = b / spb;
	for (block = a / spb; block <= last; block++){
	    pc_set_bit((uint64_t)block, bitmap, fs_info.totalblock);
	    log_mesg(3, 0, 0, fs_opt.debug, "%s: used block %" PRId64 " \n", __FILE__, block);
	    /// update progress
	    update_pui(&prog, block, block, 0);
	}
    }

    fs_close();
    /// update progress
    update_pui(&prog, 1, 1, 1);
}

void read_super_blocks(char* device, file_system_info* fs_info)
{
    struct exfat_super_block* sb;
    uint64_t free_sectors, free_clusters;
    uint32_t spb;

    fs_open(device);
    free_clusters = exfat_count_free_clusters(&ef);
    free_sectors = (uint64_t) free_clusters << ef.sb->spc_bits;
    sb = ef.sb;
    spb = sectors_per_block(sb);

    strncpy(fs_info->fs, exfat_MAGIC, FS_MAGIC_SIZE);
    fs_info->block_size  = EXFAT_SECTOR_SIZE(*sb) * spb;
    fs_info->totalblock  = le64_to_cpu(sb->sector_count) / spb;
    fs_info->usedblocks  = fs_info->totalblock - free_sectors / spb;
    fs_info->superBlockUsedBlocks = fs_info->usedblocks;
    /// the volume's true size, even when it is not a whole number of blocks
    fs_info->device_size = le64_to_cpu(sb->sector_count) * EXFAT_SECTOR_SIZE(*sb);
    fs_close();
}

