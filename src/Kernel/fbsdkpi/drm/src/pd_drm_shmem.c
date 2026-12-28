// SPDX-License-Identifier: MIT
// shmem files for drm objects, wired pages filled on first use. When memory is low the pages of buffers the gpu
// does not use go to pageable kernel memory, which xnu compresses and writes to its swap files, and come back
// with the next use

#include <linux/err.h>
#include <linux/file.h>
#include <linux/gfp.h>
#include <linux/mm.h>
#include <linux/shmem_fs.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

#include "../../pd_fbsd_os.h"

// at most this much is out at a time, IOKit's pageable map has 4 GB for everybody
#define PD_SHMEM_OUT_MAX	(2UL << (30 - PAGE_SHIFT))

struct vm_object {
	struct mtx lock;
	unsigned long npages;
	struct page **pages;
	// the pages that are out: their contents at the same offset of store, a bit each in out
	char *store;
	unsigned long *out;
	unsigned long nout;
};

static atomic_long_t pd_shmem_out;

void
pd_shmem_swap_status(int *total, int *used)
{
	*total = (int)PD_SHMEM_OUT_MAX;
	*used = (int)atomic_long_read(&pd_shmem_out);
}

// page i is not out any more. The caller holds the lock and frees what is returned after dropping it
static char *
pd_shmem_forget(struct vm_object *obj, unsigned long i)
{
	char *store = NULL;

	__clear_bit(i, obj->out);
	atomic_long_dec(&pd_shmem_out);
	if (--obj->nout == 0) {
		store = obj->store;
		obj->store = NULL;
	}
	return store;
}

static void
pd_shmem_release(struct vm_object *obj)
{
	for (unsigned long i = 0; i < obj->npages; i++) {
		if (obj->pages[i] != NULL)
			__free_page(obj->pages[i]);
	}
	atomic_long_sub(obj->nout, &pd_shmem_out);
	pdos_free_pageable(obj->store, obj->npages << PAGE_SHIFT);
	kvfree(obj->out);
	kvfree(obj->pages);
	mtx_destroy(&obj->lock);
	kfree(obj);
}

static int
pd_shmem_file_release(struct inode *inode, struct linux_file *filp)
{
	if (filp->f_shmem != NULL)
		pd_shmem_release(filp->f_shmem);
	filp->f_shmem = NULL;
	return 0;
}

static const struct file_operations pd_shmem_fops = {
	.release = pd_shmem_file_release,
};

struct linux_file *
linux_shmem_file_setup(const char *name, loff_t size, unsigned long flags)
{
	struct linux_file *filp;
	struct vm_object *obj;

	if (size <= 0)
		return ERR_PTR(-EINVAL);
	obj = kzalloc(sizeof(*obj), GFP_KERNEL);
	if (obj == NULL)
		return ERR_PTR(-ENOMEM);
	obj->npages = (size + PAGE_SIZE - 1) >> PAGE_SHIFT;
	obj->pages = kvzalloc(obj->npages * sizeof(*obj->pages), GFP_KERNEL);
	if (obj->pages == NULL) {
		kfree(obj);
		return ERR_PTR(-ENOMEM);
	}
	mtx_init(&obj->lock, "pdshmem", NULL, MTX_DEF);

	filp = linux_file_alloc();
	if (filp == NULL) {
		pd_shmem_release(obj);
		return ERR_PTR(-ENOMEM);
	}
	filp->f_shmem = obj;
	filp->f_op = &pd_shmem_fops;
	return filp;
}

struct linux_file *
linux_shmem_file_setup_with_mnt(struct vfsmount *mount, const char *name,
    loff_t size, unsigned long flags)
{
	return linux_shmem_file_setup(name, size, flags);
}

// the caller gets its own reference, dropped with put_page
struct page *
linux_shmem_read_mapping_page_gfp(vm_object_t obj, int pindex, gfp_t gfp)
{
	struct page *page, *fresh = NULL;
	char *store = NULL;

	if (obj == NULL || pindex < 0 || (unsigned long)pindex >= obj->npages)
		return ERR_PTR(-EINVAL);

	mtx_lock(&obj->lock);
	page = obj->pages[pindex];
	// with the lock held, a page somebody holds is not moved out
	if (page != NULL)
		get_page(page);
	mtx_unlock(&obj->lock);
	if (page == NULL) {
		fresh = alloc_page(GFP_KERNEL | __GFP_ZERO);
		if (fresh == NULL)
			return ERR_PTR(-ENOMEM);
		mtx_lock(&obj->lock);
		page = obj->pages[pindex];
		if (page == NULL) {
			if (obj->nout != 0 && test_bit(pindex, obj->out)) {
				memcpy(page_address(fresh), obj->store + ((size_t)pindex << PAGE_SHIFT), PAGE_SIZE);
				store = pd_shmem_forget(obj, pindex);
			}
			obj->pages[pindex] = fresh;
			page = fresh;
			fresh = NULL;
		}
		get_page(page);
		mtx_unlock(&obj->lock);
		pdos_free_pageable(store, obj->npages << PAGE_SHIFT);
		if (fresh != NULL)
			__free_page(fresh);
	}
	return page;
}

void
linux_shmem_truncate_range(vm_object_t obj, loff_t lstart, loff_t lend)
{
	unsigned long first, last;

	if (obj == NULL)
		return;
	first = (lstart + PAGE_SIZE - 1) >> PAGE_SHIFT;
	last = lend == (loff_t)-1 ? obj->npages : ((unsigned long)lend + 1) >> PAGE_SHIFT;
	if (last > obj->npages)
		last = obj->npages;

	mtx_lock(&obj->lock);
	for (unsigned long i = first; i < last; i++) {
		struct page *page = obj->pages[i];

		if (obj->nout != 0 && test_bit(i, obj->out)) {
			char *store = pd_shmem_forget(obj, i);

			if (store != NULL) {
				mtx_unlock(&obj->lock);
				pdos_free_pageable(store, obj->npages << PAGE_SHIFT);
				mtx_lock(&obj->lock);
			}
		}
		obj->pages[i] = NULL;
		if (page != NULL) {
			mtx_unlock(&obj->lock);
			__free_page(page);
			mtx_lock(&obj->lock);
		}
	}
	mtx_unlock(&obj->lock);
}

// move out the pages nobody holds. One is copied and freed at a time, so this needs little memory itself
void
pd_shmem_writeback(vm_object_t obj)
{
	static bool told;
	unsigned long moved = 0;
	char *store = NULL, *unused = NULL;
	unsigned long *out = NULL;

	if (obj == NULL || (unsigned long)atomic_long_read(&pd_shmem_out) + obj->npages > PD_SHMEM_OUT_MAX)
		return;
	if (obj->out == NULL)
		out = kvzalloc(BITS_TO_LONGS(obj->npages) * sizeof(long), GFP_KERNEL);
	if (obj->store == NULL)
		store = pdos_malloc_pageable(obj->npages << PAGE_SHIFT);

	mtx_lock(&obj->lock);
	if (obj->out == NULL) {
		obj->out = out;
		out = NULL;
	}
	if (obj->store == NULL) {
		obj->store = store;
		store = NULL;
	}
	for (unsigned long i = 0; obj->out != NULL && obj->store != NULL && i < obj->npages; i++) {
		struct page *page = obj->pages[i];

		if (page == NULL || __atomic_load_n(&page->ref_count, __ATOMIC_ACQUIRE) != 1)
			continue;
		memcpy(obj->store + (i << PAGE_SHIFT), page_address(page), PAGE_SIZE);
		__set_bit(i, obj->out);
		obj->nout++;
		atomic_long_inc(&pd_shmem_out);
		obj->pages[i] = NULL;
		mtx_unlock(&obj->lock);
		__free_page(page);
		moved++;
		mtx_lock(&obj->lock);
	}
	if (obj->nout == 0) {
		unused = obj->store;
		obj->store = NULL;
	}
	mtx_unlock(&obj->lock);
	pdos_free_pageable(store, obj->npages << PAGE_SHIFT);
	pdos_free_pageable(unused, obj->npages << PAGE_SHIFT);
	kvfree(out);
	if (moved != 0 && !told) {
		told = true;
		printf("PDDRM: memory is low, idle graphics buffers go to pageable memory\n");
	}
}
