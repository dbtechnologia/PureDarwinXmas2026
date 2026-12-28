/*
 * Copyright 2026, PureDarwin Project. All rights reserved.
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
// page pools for drivers that receive into pages, such as mt76. FreeBSD's own version needs the pool in its
// struct page and allocates a page for every packet, here that would search all of memory for one below 4 GB.
// This one takes memory in runs of pages, maps a run once, and hands the same pages out again until the
// pool goes away and the last page is back.

#include <linux/types.h>
#include <linux/dma-mapping.h>
#include <linux/gfp.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <net/page_pool/helpers.h>

#define PD_POOL_RUN_ORDER	5

struct pd_pool_run {
	struct pd_pool_run *next;
	struct page *pages;
	dma_addr_t dma;
	unsigned int order;
};

struct pd_page_pool {
	struct page_pool pool;		// first, the drivers hold a pointer to it
	spinlock_t lock;
	struct pd_pool_run *runs;
	struct page **free;		// stack of the pages nobody holds
	unsigned int nfree;
	unsigned int npages;
	unsigned int out;
	bool dead;
};

static struct pd_page_pool *
pd_pool(struct page_pool *pp)
{
	return container_of(pp, struct pd_page_pool, pool);
}

static void
pd_pool_free(struct pd_page_pool *p)
{
	struct pd_pool_run *run;

	while ((run = p->runs) != NULL) {
		p->runs = run->next;
		if ((p->pool.params.flags & PP_FLAG_DMA_MAP) != 0)
			dma_unmap_page_attrs(p->pool.params.dev, run->dma, PAGE_SIZE << run->order,
			    p->pool.params.dma_dir, DMA_ATTR_SKIP_CPU_SYNC);
		__free_pages(run->pages, run->order);
		kfree(run);
	}
	spin_lock_destroy(&p->lock);
	kfree(p->free);
	kfree(p);
}

struct page_pool *
linuxkpi_page_pool_create(const struct page_pool_params *params)
{
	struct pd_page_pool *p;

	if ((params->flags & PP_FLAG_DMA_MAP) != 0 && params->dma_dir != DMA_FROM_DEVICE
	    && params->dma_dir != DMA_BIDIRECTIONAL)
		return ERR_PTR(-EINVAL);
	if ((params->flags & PP_FLAG_DMA_SYNC_DEV) != 0
	    && ((params->flags & PP_FLAG_DMA_MAP) == 0 || params->max_len == 0))
		return ERR_PTR(-EINVAL);

	p = kzalloc(sizeof(*p), GFP_KERNEL);
	if (p == NULL)
		return ERR_PTR(-ENOMEM);
	p->pool.params = *params;
	spin_lock_init(&p->lock);
	return &p->pool;
}

void
linuxkpi_page_pool_destroy(struct page_pool *pp)
{
	struct pd_page_pool *p;
	bool idle;

	if (pp == NULL)
		return;
	p = pd_pool(pp);
	spin_lock(&p->lock);
	p->dead = true;
	idle = p->out == 0;
	spin_unlock(&p->lock);
	if (idle)
		pd_pool_free(p);
}

// called with the lock held
static bool
pd_pool_grow(struct pd_page_pool *p, gfp_t gfp)
{
	struct pd_pool_run *run;
	struct page **stack;
	unsigned int count;
	int order;

	run = kzalloc(sizeof(*run), GFP_ATOMIC);
	if (run == NULL)
		return false;

	// a fragmented machine may only have single pages left
	for (order = PD_POOL_RUN_ORDER; order >= 0; order--) {
		run->pages = alloc_pages(gfp | GFP_DMA32, order);
		if (run->pages != NULL)
			break;
	}
	if (run->pages == NULL)
		goto fail;
	run->order = order;
	count = 1U << order;

	stack = kmalloc((p->npages + count) * sizeof(*stack), GFP_ATOMIC);
	if (stack == NULL)
		goto fail_pages;

	if ((p->pool.params.flags & PP_FLAG_DMA_MAP) != 0) {
		run->dma = dma_map_page_attrs(p->pool.params.dev, run->pages, 0, PAGE_SIZE << order,
		    p->pool.params.dma_dir, DMA_ATTR_SKIP_CPU_SYNC);
		if (dma_mapping_error(p->pool.params.dev, run->dma)) {
			kfree(stack);
			goto fail_pages;
		}
	}

	if (p->nfree != 0)
		memcpy(stack, p->free, p->nfree * sizeof(*stack));
	kfree(p->free);
	p->free = stack;
	p->npages += count;
	for (unsigned int i = 0; i < count; i++) {
		struct page *page = &run->pages[i];

		page->pd_pool.pp = &p->pool;
		page->pd_pool.dma_addr = run->dma + ((dma_addr_t)i << PAGE_SHIFT);
		p->free[p->nfree++] = page;
	}
	run->next = p->runs;
	p->runs = run;
	return true;

fail_pages:
	__free_pages(run->pages, run->order);
fail:
	kfree(run);
	return false;
}

struct page *
linuxkpi_page_pool_alloc_frag(struct page_pool *pp, uint32_t *offset, size_t size, gfp_t gfp)
{
	struct pd_page_pool *p = pd_pool(pp);
	struct page *page = NULL;

	if (size > PAGE_SIZE)
		return NULL;

	spin_lock(&p->lock);
	if (p->nfree != 0 || pd_pool_grow(p, gfp)) {
		page = p->free[--p->nfree];
		p->out++;
	}
	spin_unlock(&p->lock);
	if (page == NULL)
		return NULL;

	if (offset != NULL)
		*offset = 0;
	if ((pp->params.flags & PP_FLAG_DMA_SYNC_DEV) != 0)
		dma_sync_single_for_device(pp->params.dev, page->pd_pool.dma_addr, PAGE_SIZE,
		    pp->params.dma_dir);
	return page;
}

struct page *
linuxkpi_page_pool_dev_alloc_frag(struct page_pool *pp, uint32_t *offset, size_t size)
{
	return page_pool_alloc_frag(pp, offset, size, GFP_ATOMIC | __GFP_NOWARN);
}

// the pool comes from the page: FreeBSD's netmem.h reads the caller's from the start of a struct page, where
// a page here has its address
void
linuxkpi_page_pool_put_full_page(struct page_pool *unused __unused, struct page *page,
    bool allow_direct __unused)
{
	struct pd_page_pool *p = pd_pool(page->pd_pool.pp);
	bool last;

	spin_lock(&p->lock);
	KASSERT(p->nfree < p->npages, ("page pool: page freed twice"));
	p->free[p->nfree++] = page;
	last = --p->out == 0 && p->dead;
	spin_unlock(&p->lock);
	if (last)
		pd_pool_free(p);
}

dma_addr_t
linuxkpi_page_pool_get_dma_addr(const struct page *page)
{
	return page->pd_pool.dma_addr;
}
