// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Reads the exFAT format, from Microsoft's published specification. Shared by the kext, by exfat.util and by the
// host test, so it uses nothing of the kernel but memory from the three functions the includer provides.
#ifndef EXFAT_CORE_H
#define EXFAT_CORE_H

#include <stddef.h>
#include <stdint.h>

#define EXFAT_NAME_UNITS   255                              // UTF-16 units in a name
#define EXFAT_NAME_BYTES   (EXFAT_NAME_UNITS * 3 + 1)       // the same in UTF-8, terminated
#define EXFAT_LABEL_BYTES  (15 * 3 + 1)
#define EXFAT_ENTRY        32

#define EXFAT_ATTR_READONLY 0x01
#define EXFAT_ATTR_HIDDEN   0x02
#define EXFAT_ATTR_DIR      0x10

// provided by the includer
void *exfat_alloc(size_t size);
void exfat_release(void *p, size_t size);
// reads bytes of the volume, 0 or an errno
int exfat_read_volume(void *dev, uint64_t offset, void *buf, size_t len);

struct exfat_volume {
	void *dev;
	uint64_t bytes;             // length of the volume
	uint64_t fat;               // byte offsets
	uint64_t heap;
	uint32_t clusters;          // numbered from 2
	uint32_t root;
	uint32_t serial;
	uint32_t cluster_size;
	uint32_t sector_size;
	uint32_t free_clusters;
	uint16_t *upcase;           // 65536 units
	char label[EXFAT_LABEL_BYTES];
};

struct exfat_run {
	uint32_t file;              // first cluster within the file
	uint32_t disk;              // first cluster on the volume
	uint32_t count;
};

// where the data of a file or directory is
struct exfat_chain {
	struct exfat_run *runs;
	uint32_t used, room;
	uint32_t clusters;
};

struct exfat_time {
	int64_t sec;
	uint32_t nsec;
};

struct exfat_file {
	uint64_t id;                // position of its entry on the volume, in entries
	uint64_t size;
	uint64_t valid;             // the bytes past this were never written and read as zero
	uint32_t first;
	uint16_t attributes;
	uint8_t contiguous;         // no FAT chain, the clusters follow each other
	uint16_t units;
	struct exfat_time created, modified, accessed;
	uint16_t name[EXFAT_NAME_UNITS];
};

int exfat_open(struct exfat_volume *v, void *dev);
void exfat_close(struct exfat_volume *v);
int exfat_probe(const uint8_t *boot);

void exfat_root(struct exfat_volume *v, struct exfat_file *f);
int exfat_chain_load(struct exfat_volume *v, const struct exfat_file *f, struct exfat_chain *c);
void exfat_chain_free(struct exfat_chain *c);
// byte offset on the volume of an offset in the chain, with the bytes that follow it there
int exfat_map(const struct exfat_volume *v, const struct exfat_chain *c, uint64_t off, uint64_t *disk, uint64_t *run);

// the next file at or after entry *index, which moves past it. ENOENT at the end
int exfat_next(struct exfat_volume *v, const struct exfat_chain *dir, uint32_t *index, struct exfat_file *f);
int exfat_find(struct exfat_volume *v, const struct exfat_chain *dir, const uint16_t *name, uint32_t units,
    struct exfat_file *f);

// UTF-8 of a name, terminated. Returns its length
size_t exfat_to_utf8(const uint16_t *in, uint32_t units, char *out, size_t room);
// -1 when it is not UTF-8 or does not fit
int exfat_from_utf8(const char *in, size_t len, uint16_t *out, uint32_t room);

#endif
