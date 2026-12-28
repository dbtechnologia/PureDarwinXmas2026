// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// exFAT volumes for the VFS, read only: nothing here writes to the device, so a stick can't be damaged by it.
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/buf.h>
#include <sys/dirent.h>
#include <sys/disk.h>
#include <sys/errno.h>
#include <sys/kauth.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mount.h>
#include <sys/namei.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <sys/ubc.h>
#include <sys/uio.h>
#include <sys/unistd.h>
#include <sys/utfconv.h>
#include <sys/vnode.h>
#include <sys/vnode_if.h>
#include <mach/kmod.h>
#include <vfs/vfs_support.h>

#include "exfat_core.h"

#define META_BLOCK 4096u
#define BUCKETS    256u

struct exfat_mount {
	struct exfat_volume vol;
	mount_t mp;
	vnode_t devvp;
	dev_t dev;
	uint32_t block;             // the device's, what block numbers count
	uid_t uid;
	gid_t gid;
	lck_mtx_t lock;             // the table of nodes
	LIST_HEAD(, exfat_node) nodes[BUCKETS];
};

struct exfat_node {
	LIST_ENTRY(exfat_node) link;
	struct exfat_mount *emp;
	vnode_t vp;
	int flags;                  // under the mount's lock
	lck_mtx_t lock;             // the chain
	int loaded;
	struct exfat_chain chain;
	struct exfat_file file;
};

#define NODE_BUSY   1       // its vnode is being made
#define NODE_WANTED 2

static lck_grp_t *exfat_group;
static vfstable_t exfat_table;
static int (**exfat_vnodeop_p)(void *);

#define VTOX(vp) ((struct exfat_node *)vnode_fsnode(vp))
#define VFSTOX(mp) ((struct exfat_mount *)vfs_fsprivate(mp))

int exfat_module_start(kmod_info_t *ki, void *data);
int exfat_module_stop(kmod_info_t *ki, void *data);

void *
exfat_alloc(size_t size)
{
	void *p;

	MALLOC(p, void *, size, M_TEMP, M_WAITOK);
	return p;
}

void
exfat_release(void *p, __unused size_t size)
{
	FREE(p, M_TEMP);
}

// by blocks of one size, a block of the buffer cache must always be asked for with the same size. The last
// bytes of a volume may not fill one, those go by the device's block
int
exfat_read_volume(void *dev, uint64_t off, void *buf, size_t len)
{
	struct exfat_mount *emp = dev;
	uint8_t *out = buf;

	while (len > 0) {
		uint64_t start = off / META_BLOCK * META_BLOCK;
		uint32_t size = META_BLOCK, in, n;
		buf_t bp = NULL;
		int error;

		if (emp->vol.bytes != 0 && start + size > emp->vol.bytes) {
			size = emp->block;
			start = off / size * size;
		}
		in = (uint32_t)(off - start);
		n = (uint32_t)MIN(len, size - in);
		error = (int)buf_meta_bread(emp->devvp, (daddr64_t)(start / emp->block), (int)size, NOCRED, &bp);
		if (error) {
			if (bp != NULL) {
				buf_brelse(bp);
			}
			return error;
		}
		bcopy((const char *)buf_dataptr(bp) + in, out, n);
		buf_brelse(bp);
		off += n;
		out += n;
		len -= n;
	}
	return 0;
}

static int
node_chain(struct exfat_node *np)
{
	int error = 0;

	lck_mtx_lock(&np->lock);
	if (!np->loaded) {
		error = exfat_chain_load(&np->emp->vol, &np->file, &np->chain);
		np->loaded = error == 0;
	}
	lck_mtx_unlock(&np->lock);
	return error;
}

static uint64_t
node_size(const struct exfat_node *np)
{
	return np->file.id == 0 ? (uint64_t)np->chain.clusters * np->emp->vol.cluster_size : np->file.size;
}

// the vnode of a file, with an iocount
static int
get_node(struct exfat_mount *emp, const struct exfat_file *f, vnode_t dvp, struct componentname *cnp, vnode_t *vpp)
{
	struct exfat_node *np, *made = NULL;
	struct vnode_fsparam param;
	uint32_t bucket = (uint32_t)(f->id % BUCKETS);
	int error, wanted;

	*vpp = NULLVP;
again:
	lck_mtx_lock(&emp->lock);
	LIST_FOREACH(np, &emp->nodes[bucket], link) {
		vnode_t vp;
		uint32_t vid;

		if (np->file.id != f->id) {
			continue;
		}
		if (np->flags & NODE_BUSY) {
			np->flags |= NODE_WANTED;
			msleep(np, &emp->lock, PINOD | PDROP, "exfat_node", NULL);
			goto again;
		}
		vp = np->vp;
		vid = vnode_vid(vp);
		lck_mtx_unlock(&emp->lock);
		// fails when it was reclaimed meanwhile, then it has left the table
		if (vnode_getwithvid(vp, vid) != 0) {
			goto again;
		}
		if (made != NULL) {
			lck_mtx_destroy(&made->lock, exfat_group);
			exfat_release(made, sizeof(*made));
		}
		if (dvp != NULLVP && cnp != NULL && (cnp->cn_flags & MAKEENTRY)) {
			cache_enter(dvp, vp, cnp);
		}
		*vpp = vp;
		return 0;
	}
	if (made == NULL) {
		lck_mtx_unlock(&emp->lock);
		if ((made = exfat_alloc(sizeof(*made))) == NULL) {
			return ENOMEM;
		}
		bzero(made, sizeof(*made));
		made->emp = emp;
		made->file = *f;
		made->flags = NODE_BUSY;
		lck_mtx_init(&made->lock, exfat_group, LCK_ATTR_NULL);
		goto again;
	}
	np = made;
	LIST_INSERT_HEAD(&emp->nodes[bucket], np, link);
	lck_mtx_unlock(&emp->lock);

	error = 0;
	// a directory is always read next, and the root has no other size
	if (f->attributes & EXFAT_ATTR_DIR) {
		error = node_chain(np);
	}
	if (error == 0) {
		bzero(&param, sizeof(param));
		param.vnfs_mp = emp->mp;
		param.vnfs_vtype = (f->attributes & EXFAT_ATTR_DIR) ? VDIR : VREG;
		param.vnfs_str = "exfat";
		param.vnfs_dvp = dvp;
		param.vnfs_fsnode = np;
		param.vnfs_vops = exfat_vnodeop_p;
		param.vnfs_markroot = f->id == 0;
		param.vnfs_filesize = (off_t)node_size(np);
		param.vnfs_cnp = cnp;
		param.vnfs_flags = dvp != NULLVP && cnp != NULL && (cnp->cn_flags & MAKEENTRY) ? 0 : VNFS_NOCACHE;
		error = vnode_create(VNCREATE_FLAVOR, VCREATESIZE, &param, &np->vp);
	}
	if (error == 0) {
		vnode_addfsref(np->vp);
		vnode_settag(np->vp, VT_OTHER);
		*vpp = np->vp;
	}
	lck_mtx_lock(&emp->lock);
	wanted = np->flags & NODE_WANTED;
	np->flags = 0;
	if (error) {
		LIST_REMOVE(np, link);
	}
	lck_mtx_unlock(&emp->lock);
	if (wanted) {
		wakeup(np);
	}
	if (error) {
		exfat_chain_free(&np->chain);
		lck_mtx_destroy(&np->lock, exfat_group);
		exfat_release(np, sizeof(*np));
	}
	return error;
}

static int
exfat_vnop_reclaim(struct vnop_reclaim_args *ap)
{
	struct exfat_node *np = VTOX(ap->a_vp);

	if (np == NULL) {
		return 0;
	}
	lck_mtx_lock(&np->emp->lock);
	LIST_REMOVE(np, link);
	lck_mtx_unlock(&np->emp->lock);
	vnode_removefsref(ap->a_vp);
	vnode_clearfsnode(ap->a_vp);
	exfat_chain_free(&np->chain);
	lck_mtx_destroy(&np->lock, exfat_group);
	exfat_release(np, sizeof(*np));
	return 0;
}

static int
exfat_vnop_lookup(struct vnop_lookup_args *ap)
{
	struct componentname *cnp = ap->a_cnp;
	struct exfat_node *dir = VTOX(ap->a_dvp);
	struct {
		struct exfat_file file;
		uint16_t name[EXFAT_NAME_UNITS];
	} *t;
	int error, units;

	*ap->a_vpp = NULLVP;
	if (!vnode_isdir(ap->a_dvp)) {
		return ENOTDIR;
	}
	if (cnp->cn_namelen == 1 && cnp->cn_nameptr[0] == '.') {
		if ((error = vnode_get(ap->a_dvp)) == 0) {
			*ap->a_vpp = ap->a_dvp;
		}
		return error;
	}
	if (cnp->cn_flags & ISDOTDOT) {
		// a directory holds on to the one above it
		*ap->a_vpp = vnode_getparent(ap->a_dvp);
		return *ap->a_vpp == NULLVP ? ENOENT : 0;
	}
	if ((error = node_chain(dir)) != 0) {
		return error;
	}
	if ((t = exfat_alloc(sizeof(*t))) == NULL) {
		return ENOMEM;
	}
	units = exfat_from_utf8(cnp->cn_nameptr, (size_t)cnp->cn_namelen, t->name, EXFAT_NAME_UNITS);
	error = units > 0 ? exfat_find(&dir->emp->vol, &dir->chain, t->name, (uint32_t)units, &t->file) : ENOENT;
	if (error == ENOENT && units > 0) {
		// an accent typed as a letter and a mark, sticks have the two in one
		size_t bytes = 0;

		if (utf8_decodestr((const uint8_t *)cnp->cn_nameptr, (size_t)cnp->cn_namelen, t->name, &bytes,
		    sizeof(t->name), 0, UTF_PRECOMPOSED) == 0 && bytes / 2 != (size_t)units) {
			error = exfat_find(&dir->emp->vol, &dir->chain, t->name, (uint32_t)(bytes / 2), &t->file);
		}
	}
	if (error == 0) {
		error = get_node(dir->emp, &t->file, ap->a_dvp, cnp, ap->a_vpp);
	} else if (error == ENOENT && (cnp->cn_flags & ISLASTCN) &&
	    (cnp->cn_nameiop == CREATE || cnp->cn_nameiop == RENAME)) {
		error = EROFS;
	}
	exfat_release(t, sizeof(*t));
	return error;
}

static struct timespec
to_timespec(struct exfat_time t)
{
	return (struct timespec){ .tv_sec = (time_t)t.sec, .tv_nsec = t.nsec };
}

static int
exfat_vnop_getattr(struct vnop_getattr_args *ap)
{
	struct exfat_node *np = VTOX(ap->a_vp);
	struct vnode_attr *vap = ap->a_vap;
	const struct exfat_file *f = &np->file;
	uint64_t cluster = np->emp->vol.cluster_size, size = node_size(np);
	int dir = (f->attributes & EXFAT_ATTR_DIR) != 0;

	VATTR_RETURN(vap, va_fsid, (uint32_t)np->emp->dev);
	VATTR_RETURN(vap, va_fileid, f->id == 0 ? 2 : f->id);
	VATTR_RETURN(vap, va_rdev, 0);
	VATTR_RETURN(vap, va_nlink, 1);
	VATTR_RETURN(vap, va_mode, (mode_t)((dir ? S_IFDIR : S_IFREG) | 0755));
	VATTR_RETURN(vap, va_uid, np->emp->uid);
	VATTR_RETURN(vap, va_gid, np->emp->gid);
	VATTR_RETURN(vap, va_flags, (f->attributes & EXFAT_ATTR_HIDDEN) ? UF_HIDDEN : 0);
	VATTR_RETURN(vap, va_data_size, size);
	VATTR_RETURN(vap, va_total_size, size);
	VATTR_RETURN(vap, va_total_alloc, (size + cluster - 1) / cluster * cluster);
	VATTR_RETURN(vap, va_iosize, (uint32_t)MAX(cluster, PAGE_SIZE));
	VATTR_RETURN(vap, va_gen, 0);
	VATTR_RETURN(vap, va_create_time, to_timespec(f->created));
	VATTR_RETURN(vap, va_modify_time, to_timespec(f->modified));
	VATTR_RETURN(vap, va_change_time, to_timespec(f->modified));
	VATTR_RETURN(vap, va_access_time, to_timespec(f->accessed));
	return 0;
}

static int
put_dirent(uint64_t id, uint8_t type, const char *name, size_t len, uio_t uio)
{
	struct dirent d;

	bzero(&d, sizeof(d));
	d.d_ino = (ino_t)id;
	d.d_type = type;
	d.d_namlen = (uint8_t)len;
	d.d_reclen = (uint16_t)((offsetof(struct dirent, d_name) + len + 1 + 3) & ~(size_t)3);
	bcopy(name, d.d_name, len);
	if (uio_resid(uio) < d.d_reclen) {
		return EMSGSIZE;
	}
	return uiomove((caddr_t)&d, d.d_reclen, uio);
}

// the offset is 0 and 1 for the dots, then 2 and the number of the entry
static int
exfat_vnop_readdir(struct vnop_readdir_args *ap)
{
	struct exfat_node *np = VTOX(ap->a_vp);
	uio_t uio = ap->a_uio;
	off_t offset = uio_offset(uio);
	struct {
		struct exfat_file file;
		char name[EXFAT_NAME_BYTES];
	} *t;
	int error, count = 0, eof = 0;

	if (ap->a_flags & (VNODE_READDIR_EXTENDED | VNODE_READDIR_REQSEEKOFF)) {
		return EINVAL;
	}
	if (!vnode_isdir(ap->a_vp)) {
		return ENOTDIR;
	}
	if (offset < 0 || offset > UINT32_MAX) {
		return EINVAL;
	}
	if ((error = node_chain(np)) != 0) {
		return error;
	}
	if ((t = exfat_alloc(sizeof(*t))) == NULL) {
		return ENOMEM;
	}
	for (; error == 0 && offset < 2; offset++, count++) {
		uint64_t id = np->file.id;

		if (offset == 1) {
			vnode_t parent = vnode_getparent(ap->a_vp);

			id = 0;
			if (parent != NULLVP) {
				if (vnode_mount(parent) == np->emp->mp) {
					id = VTOX(parent)->file.id;
				}
				vnode_put(parent);
			}
		}
		if ((error = put_dirent(id == 0 ? 2 : id, DT_DIR, "..", (size_t)offset + 1, uio)) != 0) {
			break;
		}
	}
	while (error == 0) {
		uint32_t index = (uint32_t)(offset - 2);
		size_t len;

		error = exfat_next(&np->emp->vol, &np->chain, &index, &t->file);
		if (error == ENOENT) {
			error = 0;
			eof = 1;
			break;
		}
		if (error) {
			break;
		}
		len = exfat_to_utf8(t->file.name, t->file.units, t->name, sizeof(t->name));
		// more bytes than a directory entry can say, only names in other scripts of over 85 letters. They open
		// by name
		if (len <= NAME_MAX) {
			error = put_dirent(t->file.id, (t->file.attributes & EXFAT_ATTR_DIR) ? DT_DIR : DT_REG, t->name, len,
			    uio);
			if (error) {
				break;
			}
			count++;
		}
		offset = (off_t)index + 2;
	}
	exfat_release(t, sizeof(*t));
	if (error == EMSGSIZE) {
		error = count > 0 ? 0 : EINVAL;
	}
	uio_setoffset(uio, offset);
	if (ap->a_eofflag != NULL) {
		*ap->a_eofflag = eof;
	}
	if (ap->a_numdirent != NULL) {
		*ap->a_numdirent = count;
	}
	return error;
}

static int
exfat_vnop_read(struct vnop_read_args *ap)
{
	struct exfat_node *np = VTOX(ap->a_vp);
	int error;

	if (vnode_isdir(ap->a_vp)) {
		return EISDIR;
	}
	if (uio_offset(ap->a_uio) < 0) {
		return EINVAL;
	}
	if (uio_resid(ap->a_uio) == 0 || (uint64_t)uio_offset(ap->a_uio) >= np->file.size) {
		return 0;
	}
	if ((error = node_chain(np)) != 0) {
		return error;
	}
	return cluster_read(ap->a_vp, ap->a_uio, (off_t)np->file.size, ap->a_ioflag);
}

static int
exfat_vnop_pagein(struct vnop_pagein_args *ap)
{
	struct exfat_node *np = VTOX(ap->a_vp);
	int error = node_chain(np);

	if (error) {
		if ((ap->a_flags & UPL_NOCOMMIT) == 0) {
			ubc_upl_abort_range(ap->a_pl, (upl_offset_t)ap->a_pl_offset, (upl_size_t)ap->a_size,
			    UPL_ABORT_ERROR | UPL_ABORT_FREE_ON_EMPTY);
		}
		return error;
	}
	return cluster_pagein(ap->a_vp, ap->a_pl, (upl_offset_t)ap->a_pl_offset, ap->a_f_offset, (int)ap->a_size,
	           (off_t)np->file.size, ap->a_flags);
}

static int
exfat_vnop_blockmap(struct vnop_blockmap_args *ap)
{
	struct exfat_node *np = VTOX(ap->a_vp);
	struct exfat_mount *emp = np->emp;
	uint64_t off = (uint64_t)ap->a_foffset, disk = 0, run = 0, written;
	int error;

	if (ap->a_bpn == NULL) {
		return 0;
	}
	if ((error = node_chain(np)) != 0) {
		return error;
	}
	// a file can have room that was never written, it reads as zero from the next block on
	written = (np->file.valid + emp->block - 1) / emp->block * emp->block;
	if (off >= written || exfat_map(&emp->vol, &np->chain, off, &disk, &run) != 0) {
		*ap->a_bpn = -1;
		run = ap->a_size;
	} else {
		*ap->a_bpn = (daddr64_t)(disk / emp->block);
		run = MIN(run, written - off);
	}
	if (ap->a_run != NULL) {
		*ap->a_run = (size_t)MIN(run, ap->a_size);
	}
	if (ap->a_poff != NULL) {
		*(int *)ap->a_poff = (int)(disk % emp->block);
	}
	return 0;
}

static int
exfat_vnop_blktooff(struct vnop_blktooff_args *ap)
{
	*ap->a_offset = (off_t)ap->a_lblkno * PAGE_SIZE_64;
	return 0;
}

static int
exfat_vnop_offtoblk(struct vnop_offtoblk_args *ap)
{
	*ap->a_lblkno = (daddr64_t)(ap->a_offset / PAGE_SIZE_64);
	return 0;
}

static int
exfat_vnop_strategy(struct vnop_strategy_args *ap)
{
	return buf_strategy(VTOX(buf_vnode(ap->a_bp))->emp->devvp, ap);
}

static int
exfat_vnop_pathconf(struct vnop_pathconf_args *ap)
{
	switch (ap->a_name) {
	case _PC_LINK_MAX:
		*ap->a_retval = 1;
		return 0;
	case _PC_NAME_MAX:
		*ap->a_retval = EXFAT_NAME_UNITS;
		return 0;
	case _PC_PATH_MAX:
		*ap->a_retval = PATH_MAX;
		return 0;
	case _PC_CHOWN_RESTRICTED:
	case _PC_NO_TRUNC:
		*ap->a_retval = 200112;
		return 0;
	case _PC_CASE_SENSITIVE:
		*ap->a_retval = 0;
		return 0;
	case _PC_CASE_PRESERVING:
		*ap->a_retval = 1;
		return 0;
	default:
		return EINVAL;
	}
}

static int
exfat_vnop_ok(__unused void *ap)
{
	return 0;
}

static int
exfat_vnop_ioctl(__unused struct vnop_ioctl_args *ap)
{
	return ENOTTY;
}

static int
exfat_vnop_readonly(__unused void *ap)
{
	return EROFS;
}

// the VFS then asks for the entries and the attributes by themselves
static int
exfat_vnop_unsupported(__unused void *ap)
{
	return ENOTSUP;
}

#define VOPFUNC int (*)(void *)
static const struct vnodeopv_entry_desc exfat_vnodeop_entries[] = {
	{ &vnop_default_desc, (VOPFUNC)vn_default_error },
	{ &vnop_lookup_desc, (VOPFUNC)exfat_vnop_lookup },
	{ &vnop_create_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_mknod_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_open_desc, (VOPFUNC)exfat_vnop_ok },
	{ &vnop_close_desc, (VOPFUNC)exfat_vnop_ok },
	{ &vnop_getattr_desc, (VOPFUNC)exfat_vnop_getattr },
	{ &vnop_setattr_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_getattrlistbulk_desc, (VOPFUNC)exfat_vnop_unsupported },
	{ &vnop_read_desc, (VOPFUNC)exfat_vnop_read },
	{ &vnop_write_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_ioctl_desc, (VOPFUNC)exfat_vnop_ioctl },
	{ &vnop_mmap_desc, (VOPFUNC)exfat_vnop_ok },
	{ &vnop_mnomap_desc, (VOPFUNC)exfat_vnop_ok },
	{ &vnop_fsync_desc, (VOPFUNC)exfat_vnop_ok },
	{ &vnop_remove_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_link_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_rename_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_mkdir_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_rmdir_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_symlink_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_readdir_desc, (VOPFUNC)exfat_vnop_readdir },
	{ &vnop_inactive_desc, (VOPFUNC)exfat_vnop_ok },
	{ &vnop_reclaim_desc, (VOPFUNC)exfat_vnop_reclaim },
	{ &vnop_strategy_desc, (VOPFUNC)exfat_vnop_strategy },
	{ &vnop_pathconf_desc, (VOPFUNC)exfat_vnop_pathconf },
	{ &vnop_bwrite_desc, (VOPFUNC)vn_bwrite },
	{ &vnop_pagein_desc, (VOPFUNC)exfat_vnop_pagein },
	{ &vnop_pageout_desc, (VOPFUNC)exfat_vnop_readonly },
	{ &vnop_blktooff_desc, (VOPFUNC)exfat_vnop_blktooff },
	{ &vnop_offtoblk_desc, (VOPFUNC)exfat_vnop_offtoblk },
	{ &vnop_blockmap_desc, (VOPFUNC)exfat_vnop_blockmap },
	{ NULL, NULL }
};

static const struct vnodeopv_desc exfat_vnodeop_opv_desc = { &exfat_vnodeop_p, exfat_vnodeop_entries };

static int
exfat_vfs_mount(mount_t mp, vnode_t devvp, __unused user_addr_t data, vfs_context_t context)
{
	struct exfat_mount *emp;
	struct vfsstatfs *st;
	int error;

	if (vfs_isupdate(mp)) {
		return vfs_iswriteupgrade(mp) ? EROFS : 0;
	}
	if (devvp == NULLVP) {
		return EINVAL;
	}
	// what another file system left in the buffer cache has other block sizes
	if ((error = buf_invalidateblks(devvp, BUF_WRITE_DATA, 0, 0)) != 0) {
		return error;
	}
	if ((emp = exfat_alloc(sizeof(*emp))) == NULL) {
		return ENOMEM;
	}
	bzero(emp, sizeof(*emp));
	emp->mp = mp;
	emp->devvp = devvp;
	emp->dev = vnode_specrdev(devvp);
	emp->uid = kauth_cred_getuid(vfs_context_ucred(context));
	emp->gid = kauth_cred_getgid(vfs_context_ucred(context));
	for (uint32_t i = 0; i < BUCKETS; i++) {
		LIST_INIT(&emp->nodes[i]);
	}
	lck_mtx_init(&emp->lock, exfat_group, LCK_ATTR_NULL);

	error = VNOP_IOCTL(devvp, DKIOCGETBLOCKSIZE, (caddr_t)&emp->block, 0, context);
	if (error == 0 && (emp->block < 512 || emp->block > META_BLOCK || !powerof2(emp->block))) {
		error = ENXIO;
	}
	if (error == 0) {
		error = exfat_open(&emp->vol, emp);
	}
	if (error == 0 && emp->vol.sector_size < emp->block) {
		exfat_close(&emp->vol);
		error = EINVAL;
	}
	if (error) {
		lck_mtx_destroy(&emp->lock, exfat_group);
		exfat_release(emp, sizeof(*emp));
		return error;
	}

	vfs_setfsprivate(mp, emp);
	vfs_setlocklocal(mp);
	vfs_setflags(mp, MNT_RDONLY | MNT_IGNORE_OWNERSHIP);
	st = vfs_statfs(mp);
	st->f_bsize = emp->vol.cluster_size;
	st->f_iosize = MAX(emp->vol.cluster_size, PAGE_SIZE);
	st->f_blocks = emp->vol.clusters;
	st->f_bfree = st->f_bavail = emp->vol.free_clusters;
	st->f_bused = st->f_blocks - st->f_bfree;
	st->f_fsid.val[0] = emp->dev;
	st->f_fsid.val[1] = vfs_typenum(mp);
	printf("exfat: \"%s\", %llu MB, mounted read-only\n", emp->vol.label, emp->vol.bytes >> 20);
	return 0;
}

static int
exfat_vfs_start(__unused mount_t mp, __unused int flags, __unused vfs_context_t context)
{
	return 0;
}

static int
exfat_vfs_unmount(mount_t mp, int mntflags, __unused vfs_context_t context)
{
	struct exfat_mount *emp = VFSTOX(mp);
	int force = (mntflags & MNT_FORCE) != 0;
	int error = vflush(mp, NULLVP, force ? FORCECLOSE : 0);

	if (error && !force) {
		return error;
	}
	vfs_setfsprivate(mp, NULL);
	exfat_close(&emp->vol);
	lck_mtx_destroy(&emp->lock, exfat_group);
	exfat_release(emp, sizeof(*emp));
	return 0;
}

static int
exfat_vfs_root(mount_t mp, vnode_t *vpp, __unused vfs_context_t context)
{
	struct exfat_mount *emp = VFSTOX(mp);
	struct exfat_file *f = exfat_alloc(sizeof(*f));
	int error;

	if (f == NULL) {
		return ENOMEM;
	}
	exfat_root(&emp->vol, f);
	error = get_node(emp, f, NULLVP, NULL, vpp);
	exfat_release(f, sizeof(*f));
	return error;
}

static int
exfat_vfs_getattr(mount_t mp, struct vfs_attr *attr, __unused vfs_context_t context)
{
	struct exfat_mount *emp = VFSTOX(mp);
	const struct exfat_volume *v = &emp->vol;

	VFSATTR_RETURN(attr, f_bsize, v->cluster_size);
	VFSATTR_RETURN(attr, f_iosize, MAX(v->cluster_size, PAGE_SIZE));
	VFSATTR_RETURN(attr, f_blocks, v->clusters);
	VFSATTR_RETURN(attr, f_bfree, v->free_clusters);
	VFSATTR_RETURN(attr, f_bavail, v->free_clusters);
	VFSATTR_RETURN(attr, f_bused, v->clusters - v->free_clusters);
	if (VFSATTR_IS_ACTIVE(attr, f_fsid)) {
		attr->f_fsid.val[0] = emp->dev;
		attr->f_fsid.val[1] = vfs_typenum(mp);
		VFSATTR_SET_SUPPORTED(attr, f_fsid);
	}
	if (VFSATTR_IS_ACTIVE(attr, f_vol_name)) {
		strlcpy(attr->f_vol_name, v->label, MAXPATHLEN);
		VFSATTR_SET_SUPPORTED(attr, f_vol_name);
	}
	if (VFSATTR_IS_ACTIVE(attr, f_capabilities)) {
		bzero(&attr->f_capabilities, sizeof(attr->f_capabilities));
		attr->f_capabilities.capabilities[VOL_CAPABILITIES_FORMAT] = VOL_CAP_FMT_NO_ROOT_TIMES |
		    VOL_CAP_FMT_CASE_PRESERVING | VOL_CAP_FMT_FAST_STATFS | VOL_CAP_FMT_2TB_FILESIZE |
		    VOL_CAP_FMT_HIDDEN_FILES;
		attr->f_capabilities.valid[VOL_CAPABILITIES_FORMAT] = VOL_CAP_FMT_PERSISTENTOBJECTIDS |
		    VOL_CAP_FMT_SYMBOLICLINKS | VOL_CAP_FMT_HARDLINKS | VOL_CAP_FMT_JOURNAL | VOL_CAP_FMT_JOURNAL_ACTIVE |
		    VOL_CAP_FMT_NO_ROOT_TIMES | VOL_CAP_FMT_SPARSE_FILES | VOL_CAP_FMT_ZERO_RUNS |
		    VOL_CAP_FMT_CASE_SENSITIVE | VOL_CAP_FMT_CASE_PRESERVING | VOL_CAP_FMT_FAST_STATFS |
		    VOL_CAP_FMT_2TB_FILESIZE | VOL_CAP_FMT_OPENDENYMODES | VOL_CAP_FMT_HIDDEN_FILES;
		attr->f_capabilities.capabilities[VOL_CAPABILITIES_INTERFACES] = VOL_CAP_INT_ADVLOCK | VOL_CAP_INT_FLOCK;
		attr->f_capabilities.valid[VOL_CAPABILITIES_INTERFACES] = VOL_CAP_INT_SEARCHFS | VOL_CAP_INT_ATTRLIST |
		    VOL_CAP_INT_NFSEXPORT | VOL_CAP_INT_READDIRATTR | VOL_CAP_INT_EXCHANGEDATA | VOL_CAP_INT_COPYFILE |
		    VOL_CAP_INT_ALLOCATE | VOL_CAP_INT_VOL_RENAME | VOL_CAP_INT_ADVLOCK | VOL_CAP_INT_FLOCK;
		VFSATTR_SET_SUPPORTED(attr, f_capabilities);
	}
	return 0;
}

static int
exfat_vfs_sync(__unused mount_t mp, __unused int waitfor, __unused vfs_context_t context)
{
	return 0;
}

static int
exfat_vfs_init(__unused struct vfsconf *conf)
{
	return 0;
}

static struct vfsops exfat_vfsops = {
	.vfs_mount = exfat_vfs_mount,
	.vfs_start = exfat_vfs_start,
	.vfs_unmount = exfat_vfs_unmount,
	.vfs_root = exfat_vfs_root,
	.vfs_getattr = exfat_vfs_getattr,
	.vfs_sync = exfat_vfs_sync,
	.vfs_init = exfat_vfs_init,
};

int
exfat_module_start(__unused kmod_info_t *ki, __unused void *data)
{
	struct vnodeopv_desc *ops[] = { __DECONST(struct vnodeopv_desc *, &exfat_vnodeop_opv_desc) };
	struct vfs_fsentry entry;

	exfat_group = lck_grp_alloc_init("exfat", LCK_GRP_ATTR_NULL);
	bzero(&entry, sizeof(entry));
	entry.vfe_vfsops = &exfat_vfsops;
	entry.vfe_vopcnt = 1;
	entry.vfe_opvdescs = ops;
	strlcpy(entry.vfe_fsname, "exfat", sizeof(entry.vfe_fsname));
	// plain directory entries, the VFS turns them into what a caller asks for
	entry.vfe_flags = VFS_TBLTHREADSAFE | VFS_TBLFSNODELOCK | VFS_TBLNOTYPENUM | VFS_TBLLOCALVOL | VFS_TBL64BITREADY;
	if (vfs_fsadd(&entry, &exfat_table) != 0) {
		lck_grp_free(exfat_group);
		return KERN_FAILURE;
	}
	return KERN_SUCCESS;
}

int
exfat_module_stop(__unused kmod_info_t *ki, __unused void *data)
{
	if (vfs_fsremove(exfat_table) != 0) {
		return KERN_FAILURE;
	}
	lck_grp_free(exfat_group);
	return KERN_SUCCESS;
}
