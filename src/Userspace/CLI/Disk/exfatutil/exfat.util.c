// exfat.util - the loadable_fs(5) probe diskarbitrationd runs for exFAT volumes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// exfat.util -p <bsdname> [removable|fixed] [readonly|writable] prints the label

#include <sys/disk.h>
#include <sys/ioctl.h>
#include <sys/loadable_fs.h>
#include <sys/param.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "exfat_core.h"

static int fd = -1;
static uint32_t devBlock = 512;

void *exfat_alloc(size_t size)
{
    return malloc(size);
}

void exfat_release(void *p, size_t size)
{
    (void)size;
    free(p);
}

// disk devices take whole blocks only, read the blocks around the range
int exfat_read_volume(void *dev, uint64_t off, void *buf, size_t len)
{
    uint64_t start = off / devBlock * devBlock;
    size_t span = (size_t)((off + len + devBlock - 1) / devBlock * devBlock - start);
    uint8_t *tmp = malloc(span);
    int ok;

    (void)dev;
    if (tmp == NULL)
        return ENOMEM;
    ok = pread(fd, tmp, span, (off_t)start) == (ssize_t)span;
    if (ok)
        memcpy(buf, tmp + (off - start), len);
    free(tmp);
    return ok ? 0 : EIO;
}

static int openDevice(const char *bsd)
{
    char path[MAXPATHLEN];

    snprintf(path, sizeof(path), "/dev/r%s", bsd);
    fd = open(path, O_RDONLY);
    if (fd < 0)
        fd = open(bsd, O_RDONLY);
    if (fd < 0)
        return -1;
    if (ioctl(fd, DKIOCGETBLOCKSIZE, &devBlock) != 0 || devBlock == 0 || devBlock > 65536)
        devBlock = 512;
    return 0;
}

int main(int argc, char *argv[])
{
    struct exfat_volume vol;

    if (argc < 3 || argv[1][0] != '-') {
        fprintf(stderr, "usage: %s -p <device> [removable|fixed] [readonly|writable]\n", getprogname());
        return FSUR_INVAL;
    }
    if (openDevice(argv[2]) != 0 || exfat_open(&vol, NULL) != 0)
        return FSUR_UNRECOGNIZED;
    if (argv[1][1] != FSUC_PROBE)
        return argv[1][1] == 'q' ? FSUR_IO_SUCCESS : FSUR_INVAL;
    printf("%s\n", vol.label);
    return FSUR_RECOGNIZED;
}
