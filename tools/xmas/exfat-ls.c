// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Lists an exFAT image with the code of the kext: size, sum of the contents and path of each file, for comparing
// with what another system reads from it. Run it on damaged images too, built with -fsanitize=address,undefined.
//   d=src/Kernel/Extensions/Filesystems/exfat; cc -I $d tools/xmas/exfat-ls.c $d/exfat_core.c -o exfat-ls
#include "exfat_core.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

void *exfat_alloc(size_t n) { return malloc(n); }
void exfat_release(void *p, size_t n) { (void)n; free(p); }

int exfat_read_volume(void *dev, uint64_t off, void *buf, size_t len)
{
	return pread(*(int *)dev, buf, len, (off_t)off) == (ssize_t)len ? 0 : EIO;
}

static uint8_t *chunk;

static int list(struct exfat_volume *v, struct exfat_file *dir, const char *path, int depth)
{
	struct exfat_chain c, d;
	struct exfat_file *f = malloc(sizeof(*f)), *g = malloc(sizeof(*g));
	uint32_t index = 0;
	int error = exfat_chain_load(v, dir, &c), bad = 0;

	while (error == 0 && (error = exfat_next(v, &c, &index, f)) == 0) {
		char name[EXFAT_NAME_BYTES], full[4096];
		uint16_t low[EXFAT_NAME_UNITS];
		int units;

		exfat_to_utf8(f->name, f->units, name, sizeof(name));
		snprintf(full, sizeof(full), "%s/%s", path, name);
		// found again by its name in small letters
		for (char *p = name; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;
		units = exfat_from_utf8(name, strlen(name), low, EXFAT_NAME_UNITS);
		if (units < 0 || exfat_find(v, &c, low, units, g) != 0 || g->id != f->id)
			printf("NOT FOUND %s\n", full), bad = 1;
		if (f->attributes & EXFAT_ATTR_DIR) {
			printf("dir %lld %s\n", (long long)f->modified.sec, full);
			if (depth < 40) bad |= list(v, f, full, depth + 1);
			continue;
		}
		uint64_t sum = 1469598103934665603ull;
		if (exfat_chain_load(v, f, &d) != 0) { printf("BAD CHAIN %s\n", full); bad = 1; continue; }
		for (uint64_t off = 0; off < f->valid;) {
			uint64_t disk, run;
			if (exfat_map(v, &d, off, &disk, &run) != 0) { bad = 1; break; }
			if (run > f->valid - off) run = f->valid - off;
			if (run > 1 << 20) run = 1 << 20;
			if (exfat_read_volume(v->dev, disk, chunk, run) != 0) { bad = 1; break; }
			for (uint64_t i = 0; i < run; i++) sum = (sum ^ chunk[i]) * 1099511628211ull;
			off += run;
		}
		for (uint64_t off = f->valid; off < f->size; off++) sum = sum * 1099511628211ull;
		printf("%016llx %llu %lld %s%s\n", (unsigned long long)sum, (unsigned long long)f->size,
		    (long long)f->modified.sec, full, d.used > 1 ? "\t(in pieces)" : "");
		exfat_chain_free(&d);
	}
	if (error != ENOENT) printf("error %d in %s\n", error, path), bad = 1;
	exfat_chain_free(&c);
	free(f); free(g);
	return bad;
}

int main(int argc, char **argv)
{
	struct exfat_volume v;
	struct exfat_file root;
	int fd = argc > 1 ? open(argv[1], O_RDONLY) : -1, error, bad;

	if (fd < 0) { fprintf(stderr, "usage: exfat-ls image\n"); return 2; }
	if ((error = exfat_open(&v, &fd)) != 0) { printf("open: error %d\n", error); return 1; }
	fprintf(stderr, "label \"%s\", clusters %u of %u bytes, free %u\n", v.label, v.clusters, v.cluster_size, v.free_clusters);
	chunk = malloc(1 << 20);
	exfat_root(&v, &root);
	bad = list(&v, &root, "", 0);
	exfat_close(&v);
	free(chunk);
	return bad;
}
