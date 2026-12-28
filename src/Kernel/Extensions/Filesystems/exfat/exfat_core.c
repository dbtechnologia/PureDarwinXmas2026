// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Nothing on the volume is trusted: offsets, chains and counts are checked before use, a stick can come from anywhere.
#include "exfat_core.h"

#ifdef KERNEL
#include <sys/errno.h>
#include <sys/systm.h>
#include <libkern/libkern.h>
#else
#include <errno.h>
#include <string.h>
#endif

#define UPCASE_UNITS      65536u
#define MAX_DIR_BYTES     (256u << 20)      // the format's own limit

#define ENTRY_BITMAP  0x81
#define ENTRY_UPCASE  0x82
#define ENTRY_LABEL   0x83
#define ENTRY_FILE    0x85
#define ENTRY_STREAM  0xC0
#define ENTRY_NAME    0xC1

static uint16_t
le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t
le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t
le64(const uint8_t *p)
{
	return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

int
exfat_probe(const uint8_t *b)
{
	return b[0] == 0xEB && b[1] == 0x76 && b[2] == 0x90 && memcmp(b + 3, "EXFAT   ", 8) == 0 &&
	       b[510] == 0x55 && b[511] == 0xAA;
}

static int
valid_cluster(const struct exfat_volume *v, uint32_t c)
{
	return c >= 2 && c - 2 < v->clusters;
}

void
exfat_chain_free(struct exfat_chain *c)
{
	if (c->runs != NULL) {
		exfat_release(c->runs, c->room * sizeof(*c->runs));
	}
	memset(c, 0, sizeof(*c));
}

static int
add_run(struct exfat_chain *c, uint32_t disk, uint32_t count)
{
	struct exfat_run *last = c->used ? &c->runs[c->used - 1] : NULL;

	if (last != NULL && last->disk + last->count == disk) {
		last->count += count;
	} else {
		if (c->used == c->room) {
			uint32_t room = c->room ? c->room * 2 : 4;
			struct exfat_run *runs = exfat_alloc(room * sizeof(*runs));

			if (runs == NULL) {
				return ENOMEM;
			}
			if (c->runs != NULL) {
				memcpy(runs, c->runs, c->used * sizeof(*runs));
				exfat_release(c->runs, c->room * sizeof(*runs));
			}
			c->runs = runs;
			c->room = room;
		}
		c->runs[c->used++] = (struct exfat_run){ .file = c->clusters, .disk = disk, .count = count };
	}
	c->clusters += count;
	return 0;
}

// follows the FAT for need clusters, or to the end of the chain when need is 0
static int
follow_fat(struct exfat_volume *v, uint32_t first, uint32_t need, struct exfat_chain *c)
{
	const size_t window = 4096;
	uint64_t have = UINT64_MAX;
	uint32_t cluster = first;
	uint8_t *fat = exfat_alloc(window);
	int error = 0;

	if (fat == NULL) {
		return ENOMEM;
	}
	for (;;) {
		uint64_t at, start;
		size_t len;

		// a chain longer than the volume goes round in circles
		if (!valid_cluster(v, cluster) || c->clusters >= v->clusters) {
			error = EIO;
			break;
		}
		if ((error = add_run(c, cluster, 1)) != 0 || (need != 0 && c->clusters == need)) {
			break;
		}
		at = v->fat + (uint64_t)cluster * 4;
		start = at / window * window;
		if (start != have) {
			len = v->bytes - start < window ? (size_t)(v->bytes - start) : window;
			if ((error = exfat_read_volume(v->dev, start, fat, len)) != 0) {
				break;
			}
			have = start;
		}
		cluster = le32(fat + (at - start));
		if (cluster == 0xFFFFFFFFu) {
			error = need != 0 ? EIO : 0;
			break;
		}
	}
	exfat_release(fat, window);
	return error;
}

int
exfat_chain_load(struct exfat_volume *v, const struct exfat_file *f, struct exfat_chain *c)
{
	uint64_t need = (f->size + v->cluster_size - 1) / v->cluster_size;
	int error;

	memset(c, 0, sizeof(*c));
	// the root says no size, only its chain does
	if (f->id == 0) {
		error = follow_fat(v, f->first, 0, c);
	} else if (f->size == 0) {
		return 0;
	} else if (need > v->clusters || !valid_cluster(v, f->first)) {
		return EIO;
	} else if (f->contiguous) {
		error = need > v->clusters - (f->first - 2) ? EIO : add_run(c, f->first, (uint32_t)need);
	} else {
		error = follow_fat(v, f->first, (uint32_t)need, c);
	}
	if (error) {
		exfat_chain_free(c);
	}
	return error;
}

int
exfat_map(const struct exfat_volume *v, const struct exfat_chain *c, uint64_t off, uint64_t *disk, uint64_t *run)
{
	uint64_t cluster = off / v->cluster_size;
	uint32_t in = (uint32_t)(off % v->cluster_size);
	uint32_t lo = 0, hi = c->used;

	if (cluster >= c->clusters) {
		return ERANGE;
	}
	while (hi - lo > 1) {
		uint32_t mid = lo + (hi - lo) / 2;

		if (c->runs[mid].file <= cluster) {
			lo = mid;
		} else {
			hi = mid;
		}
	}
	cluster -= c->runs[lo].file;
	*disk = v->heap + (uint64_t)(c->runs[lo].disk - 2 + cluster) * v->cluster_size + in;
	*run = (uint64_t)(c->runs[lo].count - cluster) * v->cluster_size - in;
	return 0;
}

static int
read_chain(struct exfat_volume *v, const struct exfat_chain *c, uint64_t off, uint8_t *buf, size_t len)
{
	while (len > 0) {
		uint64_t disk, run;
		size_t n;
		int error = exfat_map(v, c, off, &disk, &run);

		if (error) {
			return error;
		}
		n = run < len ? (size_t)run : len;
		if ((error = exfat_read_volume(v->dev, disk, buf, n)) != 0) {
			return error;
		}
		off += n;
		buf += n;
		len -= n;
	}
	return 0;
}

// a directory is read in windows of one page
struct window {
	uint64_t start;
	size_t len;
	uint8_t data[4096];
};

static int
read_entry(struct exfat_volume *v, const struct exfat_chain *dir, struct window *w, uint32_t index, uint8_t **entry)
{
	uint64_t off = (uint64_t)index * EXFAT_ENTRY;
	uint64_t end = (uint64_t)dir->clusters * v->cluster_size;
	int error;

	if (off >= end || off >= MAX_DIR_BYTES) {
		return ENOENT;
	}
	if (w->len == 0 || off < w->start || off >= w->start + w->len) {
		w->start = off / sizeof(w->data) * sizeof(w->data);
		w->len = end - w->start < sizeof(w->data) ? (size_t)(end - w->start) : sizeof(w->data);
		if ((error = read_chain(v, dir, w->start, w->data, w->len)) != 0) {
			w->len = 0;
			return error;
		}
	}
	*entry = w->data + (off - w->start);
	return 0;
}

static int64_t
days_from_civil(int y, int m, int d)
{
	int64_t era, yoe, doy;

	y -= m <= 2;
	era = y / 400;
	yoe = y - era * 400;
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

// a DOS time, hundredths of a second past it and the offset from UTC in quarters of an hour
static struct exfat_time
decode_time(uint32_t t, uint8_t hundredths, uint8_t zone)
{
	struct exfat_time r = { 0, 0 };
	int month = t >> 21 & 15, day = t >> 16 & 31;

	if (month < 1 || month > 12 || day < 1) {
		return r;
	}
	r.sec = days_from_civil(1980 + (int)(t >> 25), month, day) * 86400 +
	    (t >> 11 & 31) * 3600 + (t >> 5 & 63) * 60 + (t & 31) * 2;
	if (hundredths < 200) {
		r.sec += hundredths / 100;
		r.nsec = hundredths % 100 * 10000000u;
	}
	if (zone & 0x80) {
		int quarters = zone & 0x7F;

		r.sec -= (quarters >= 64 ? quarters - 128 : quarters) * 900;
	}
	return r;
}

static uint16_t
sum_entry(uint16_t sum, const uint8_t *e, int first)
{
	for (int i = 0; i < EXFAT_ENTRY; i++) {
		if (first && (i == 2 || i == 3)) {
			continue;       // the checksum itself
		}
		sum = (uint16_t)((sum << 15 | sum >> 1) + e[i]);
	}
	return sum;
}

// reads the set of entries at *index. EINVAL for one that is damaged, the caller goes on behind it
static int
read_set(struct exfat_volume *v, const struct exfat_chain *dir, struct window *w, uint32_t index, uint8_t *head,
    struct exfat_file *f)
{
	uint32_t secondary = head[1], units = 0;
	uint16_t want = le16(head + 2), sum = sum_entry(0, head, 1);
	uint64_t disk, run;
	uint8_t *e;
	int error;

	if (secondary < 2 || secondary > 18) {
		return EINVAL;
	}
	if ((error = exfat_map(v, dir, (uint64_t)index * EXFAT_ENTRY, &disk, &run)) != 0) {
		return error;
	}
	memset(f, 0, sizeof(*f));
	f->id = disk / EXFAT_ENTRY;
	f->attributes = le16(head + 4);
	f->created = decode_time(le32(head + 8), head[20], head[22]);
	f->modified = decode_time(le32(head + 12), head[21], head[23]);
	f->accessed = decode_time(le32(head + 16), 0, head[24]);

	// head is in the window, which the next reads may replace
	for (uint32_t i = 1; i <= secondary; i++) {
		if ((error = read_entry(v, dir, w, index + i, &e)) != 0) {
			return error == ENOENT ? EINVAL : error;
		}
		sum = sum_entry(sum, e, 0);
		if (i == 1) {
			if (e[0] != ENTRY_STREAM) {
				return EINVAL;
			}
			f->contiguous = (e[1] & 2) != 0;
			f->units = e[3];
			f->valid = le64(e + 8);
			f->first = le32(e + 20);
			f->size = le64(e + 24);
		} else if (e[0] == ENTRY_NAME) {
			for (int k = 0; k < 15 && units < f->units; k++) {
				f->name[units++] = le16(e + 2 + k * 2);
			}
		}
	}
	if (sum != want || f->units == 0 || units != f->units || f->valid > f->size ||
	    f->size > (uint64_t)v->clusters * v->cluster_size) {
		return EINVAL;
	}
	if (f->attributes & EXFAT_ATTR_DIR) {
		f->valid = f->size;
	}
	return 0;
}

static int
next_file(struct exfat_volume *v, const struct exfat_chain *dir, struct window *w, uint32_t *index,
    struct exfat_file *f)
{
	for (;;) {
		uint8_t *e;
		int error = read_entry(v, dir, w, *index, &e);

		if (error) {
			return error;
		}
		if (e[0] == 0) {
			return ENOENT;  // nothing was used from here on
		}
		if (e[0] == ENTRY_FILE) {
			uint32_t secondary = e[1];

			error = read_set(v, dir, w, *index, e, f);
			if (error == 0) {
				*index += 1 + secondary;
				return 0;
			}
			if (error != EINVAL) {
				return error;
			}
		}
		(*index)++;
	}
}

int
exfat_next(struct exfat_volume *v, const struct exfat_chain *dir, uint32_t *index, struct exfat_file *f)
{
	struct window *w = exfat_alloc(sizeof(*w));
	int error;

	if (w == NULL) {
		return ENOMEM;
	}
	w->len = 0;
	error = next_file(v, dir, w, index, f);
	exfat_release(w, sizeof(*w));
	return error;
}

int
exfat_find(struct exfat_volume *v, const struct exfat_chain *dir, const uint16_t *name, uint32_t units,
    struct exfat_file *f)
{
	struct window *w = exfat_alloc(sizeof(*w));
	uint32_t index = 0;
	int error;

	if (w == NULL) {
		return ENOMEM;
	}
	w->len = 0;
	while ((error = next_file(v, dir, w, &index, f)) == 0) {
		uint32_t i;

		for (i = 0; f->units == units && i < units && v->upcase[f->name[i]] == v->upcase[name[i]]; i++) {
		}
		if (f->units == units && i == units) {
			break;
		}
	}
	exfat_release(w, sizeof(*w));
	return error;
}

size_t
exfat_to_utf8(const uint16_t *in, uint32_t units, char *out, size_t room)
{
	size_t n = 0;

	for (uint32_t i = 0; i < units; i++) {
		uint32_t c = in[i];
		size_t len;

		if (c >= 0xD800 && c < 0xDC00 && i + 1 < units && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000) {
			c = 0x10000 + ((c - 0xD800) << 10) + (in[++i] - 0xDC00u);
		} else if (c >= 0xD800 && c < 0xE000) {
			c = 0xFFFD;
		} else if (c == '/' || c == 0) {
			c = '_';        // neither can be in a name here
		}
		len = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
		if (n + len >= room) {
			break;
		}
		if (len == 1) {
			out[n] = (char)c;
		} else {
			static const uint8_t lead[] = { 0, 0, 0xC0, 0xE0, 0xF0 };

			for (size_t k = len - 1; k > 0; k--, c >>= 6) {
				out[n + k] = (char)(0x80 | (c & 0x3F));
			}
			out[n] = (char)(lead[len] | c);
		}
		n += len;
	}
	out[n] = 0;
	return n;
}

int
exfat_from_utf8(const char *in, size_t len, uint16_t *out, uint32_t room)
{
	const uint8_t *p = (const uint8_t *)in;
	uint32_t n = 0;

	for (size_t i = 0; i < len;) {
		uint32_t c = p[i++];
		int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;

		if (more < 0 || len - i < (size_t)more) {
			return -1;
		}
		c &= more == 0 ? 0x7F : 0x3Fu >> more;
		while (more-- > 0) {
			if ((p[i] & 0xC0) != 0x80) {
				return -1;
			}
			c = c << 6 | (p[i++] & 0x3F);
		}
		if (c >= 0x10000) {
			if (c > 0x10FFFF || n + 2 > room) {
				return -1;
			}
			out[n++] = (uint16_t)(0xD800 + ((c - 0x10000) >> 10));
			out[n++] = (uint16_t)(0xDC00 + ((c - 0x10000) & 0x3FF));
		} else {
			if (n + 1 > room) {
				return -1;
			}
			out[n++] = (uint16_t)c;
		}
	}
	return (int)n;
}

void
exfat_root(struct exfat_volume *v, struct exfat_file *f)
{
	memset(f, 0, sizeof(*f));
	f->first = v->root;
	f->attributes = EXFAT_ATTR_DIR;
}

// the table is a list of units, 0xFFFF and a count stands for that many that map to themselves
static int
load_upcase(struct exfat_volume *v, const uint8_t *entry)
{
	struct exfat_file f = { .id = 1, .size = le64(entry + 24), .first = le32(entry + 20) };
	struct exfat_chain c;
	uint8_t *raw;
	int error;

	if (f.size == 0 || f.size > UPCASE_UNITS * 2 || f.size % 2 != 0) {
		return EINVAL;
	}
	if ((error = exfat_chain_load(v, &f, &c)) != 0) {
		return error;
	}
	if ((raw = exfat_alloc((size_t)f.size)) == NULL) {
		exfat_chain_free(&c);
		return ENOMEM;
	}
	error = read_chain(v, &c, 0, raw, (size_t)f.size);
	if (error == 0) {
		uint32_t unit = 0;

		for (size_t i = 0; i + 1 < f.size && unit < UPCASE_UNITS; i += 2) {
			uint16_t x = le16(raw + i);

			if (x == 0xFFFF && i + 3 < f.size) {
				i += 2;
				unit += le16(raw + i);
			} else {
				v->upcase[unit++] = x;
			}
		}
	}
	exfat_release(raw, (size_t)f.size);
	exfat_chain_free(&c);
	return error;
}

static int
count_free(struct exfat_volume *v, const uint8_t *entry)
{
	uint64_t bytes = ((uint64_t)v->clusters + 7) / 8;
	struct exfat_file f = { .id = 1, .size = bytes, .first = le32(entry + 20) };
	struct exfat_chain c;
	const size_t step = 65536;
	uint8_t *buf;
	uint32_t used = 0;
	int error;

	if (le64(entry + 24) < bytes) {
		return EINVAL;
	}
	if ((error = exfat_chain_load(v, &f, &c)) != 0) {
		return error;
	}
	if ((buf = exfat_alloc(step)) == NULL) {
		exfat_chain_free(&c);
		return ENOMEM;
	}
	for (uint64_t off = 0; error == 0 && off < bytes; off += step) {
		size_t len = bytes - off < step ? (size_t)(bytes - off) : step;

		if ((error = read_chain(v, &c, off, buf, len)) != 0) {
			break;
		}
		for (size_t i = 0; i < len; i++) {
			uint8_t b = buf[i];

			if (off + i == bytes - 1 && v->clusters % 8 != 0) {
				b &= (1u << v->clusters % 8) - 1;
			}
			for (; b != 0; b &= b - 1) {
				used++;
			}
		}
	}
	v->free_clusters = v->clusters - used;
	exfat_release(buf, step);
	exfat_chain_free(&c);
	return error;
}

// the root holds the label, the case table and the bitmap of used clusters among its files
static int
read_root(struct exfat_volume *v)
{
	struct exfat_file root;
	struct exfat_chain c;
	struct window *w;
	int error, table = 0;

	exfat_root(v, &root);
	if ((error = exfat_chain_load(v, &root, &c)) != 0) {
		return error;
	}
	if ((w = exfat_alloc(sizeof(*w))) == NULL) {
		exfat_chain_free(&c);
		return ENOMEM;
	}
	w->len = 0;
	for (uint32_t i = 0;; i++) {
		uint8_t *e;

		if ((error = read_entry(v, &c, w, i, &e)) != 0 || e[0] == 0) {
			break;
		}
		if (e[0] == ENTRY_LABEL && e[1] <= 11) {
			uint16_t units[11];

			for (int k = 0; k < e[1]; k++) {
				units[k] = le16(e + 2 + k * 2);
			}
			exfat_to_utf8(units, e[1], v->label, sizeof(v->label));
		} else if (e[0] == ENTRY_UPCASE && !table) {
			if ((error = load_upcase(v, e)) != 0) {
				break;
			}
			table = 1;
		} else if (e[0] == ENTRY_BITMAP && (e[1] & 1) == 0) {
			// only the free space comes from it
			(void)count_free(v, e);
		}
	}
	if (error == ENOENT) {
		error = 0;
	}
	exfat_release(w, sizeof(*w));
	exfat_chain_free(&c);
	return error;
}

int
exfat_open(struct exfat_volume *v, void *dev)
{
	uint8_t boot[512];
	uint64_t sectors, fat_end;
	uint32_t fat_len;
	int error, shift, per;

	memset(v, 0, sizeof(*v));
	v->dev = dev;
	if ((error = exfat_read_volume(dev, 0, boot, sizeof(boot))) != 0) {
		return error;
	}
	if (!exfat_probe(boot)) {
		return EINVAL;
	}
	shift = boot[108];
	per = boot[109];
	if (shift < 9 || shift > 12 || per > 25 - shift || boot[110] < 1 || boot[110] > 2) {
		return EINVAL;
	}
	sectors = le64(boot + 72);
	fat_len = le32(boot + 84);
	v->clusters = le32(boot + 92);
	v->root = le32(boot + 96);
	v->serial = le32(boot + 100);
	v->sector_size = 1u << shift;
	v->cluster_size = 1u << (shift + per);
	if (sectors > UINT64_MAX >> 13 || v->clusters == 0 || v->clusters > 0xFFFFFFF5u) {
		return EINVAL;
	}
	v->bytes = sectors << shift;
	// the second FAT is the one in use when the volume says so
	v->fat = ((uint64_t)le32(boot + 80) + (boot[110] == 2 && (boot[106] & 1) ? fat_len : 0)) << shift;
	v->heap = (uint64_t)le32(boot + 88) << shift;
	fat_end = v->fat + ((uint64_t)fat_len << shift);
	if (v->fat < 24u * v->sector_size || fat_end > v->heap ||
	    ((uint64_t)v->clusters + 2) * 4 > (uint64_t)fat_len << shift ||
	    v->heap > v->bytes || (uint64_t)v->clusters > (v->bytes - v->heap) / v->cluster_size ||
	    !valid_cluster(v, v->root)) {
		return EINVAL;
	}
	if ((v->upcase = exfat_alloc(UPCASE_UNITS * 2)) == NULL) {
		return ENOMEM;
	}
	for (uint32_t i = 0; i < UPCASE_UNITS; i++) {
		v->upcase[i] = (uint16_t)i;
	}
	if ((error = read_root(v)) != 0) {
		exfat_close(v);
	}
	return error;
}

void
exfat_close(struct exfat_volume *v)
{
	if (v->upcase != NULL) {
		exfat_release(v->upcase, UPCASE_UNITS * 2);
		v->upcase = NULL;
	}
}
