/*-
 * Copyright (c) 2020 Emmanuel Vadot <manu@FreeBSD.org>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/queue.h>
#include <sys/eventhandler.h>
#include <sys/sx.h>

#include <linux/compat.h>
#include <linux/shrinker.h>
#include <linux/slab.h>

TAILQ_HEAD(, shrinker) lkpi_shrinkers = TAILQ_HEAD_INITIALIZER(lkpi_shrinkers);
static struct sx sx_shrinker;

#ifdef __PUREDARWIN__
#include "../../../../pd_fbsd_os.h"

static void pd_lowmem_thread(void *);
static bool pd_lowmem_started;
#endif

struct shrinker *
linuxkpi_shrinker_alloc(unsigned int flags, const char *fmt, ...)
{
	struct shrinker *shrinker;

	shrinker = kzalloc(sizeof(*shrinker), GFP_KERNEL);
	if (shrinker == NULL)
		return (NULL);

	shrinker->flags = flags | SHRINKER_ALLOCATED;
	shrinker->seeks = DEFAULT_SEEKS;

	return (shrinker);
}

int
linuxkpi_register_shrinker(struct shrinker *s)
{

	KASSERT(s != NULL, ("NULL shrinker"));
	KASSERT(s->count_objects != NULL, ("NULL shrinker"));
	KASSERT(s->scan_objects != NULL, ("NULL shrinker"));
	sx_xlock(&sx_shrinker);
	s->flags |= SHRINKER_REGISTERED;
	TAILQ_INSERT_TAIL(&lkpi_shrinkers, s, next);
#ifdef __PUREDARWIN__
	if (!pd_lowmem_started)
		pd_lowmem_started = pdos_thread_start(pd_lowmem_thread, NULL) != NULL;
#endif
	sx_xunlock(&sx_shrinker);
	return (0);
}

void
linuxkpi_unregister_shrinker(struct shrinker *s)
{

	sx_xlock(&sx_shrinker);
	TAILQ_REMOVE(&lkpi_shrinkers, s, next);
	s->flags &= ~SHRINKER_REGISTERED;
	sx_xunlock(&sx_shrinker);
}

void
linuxkpi_shrinker_free(struct shrinker *shrinker)
{

	if (shrinker->flags & SHRINKER_REGISTERED)
		unregister_shrinker(shrinker);

	kfree(shrinker);
}

void
linuxkpi_synchronize_shrinkers(void)
{

	sx_xlock(&sx_shrinker);
	sx_xunlock(&sx_shrinker);
}

#define	SHRINKER_BATCH	512

#ifdef __PUREDARWIN__
/*
 * There is no vm_lowmem event here. A thread waits for xnu's memory pressure level and
 * asks each shrinker for a part of what it has, more the less memory there is, so that
 * the buffers in use are not all thrown out and brought back at once.
 */
static void
pd_shrink_some(struct shrinker *s, int level)
{
	struct shrink_control sc = { 0 };
	unsigned long count, target, batch, scanned = 0;

	count = s->count_objects(s, &sc);
	if (count == 0)
		return;
	target = count >> (4 - level);
	if (target == 0)
		target = count;
	batch = s->batch ? s->batch : SHRINKER_BATCH;
	while (scanned < target) {
		sc.nr_to_scan = MIN(batch, target - scanned);
		sc.nr_scanned = sc.nr_to_scan;
		if (s->scan_objects(s, &sc) == SHRINK_STOP)
			break;
		scanned += sc.nr_to_scan;
	}
}

static void
pd_lowmem_thread(void *arg __unused)
{
	struct shrinker *s;
	int level, last = 0;
	unsigned int wait = 1;
	int64_t ended = 0;

	while ((level = pdos_wait_low_memory()) > 0) {
		/* at the same level again and again wait longer, up to 16 seconds */
		if (level > last || pdos_uptime_us() - ended > 2000000)
			wait = 1;
		else if (wait < 16)
			wait *= 2;
		last = level;
		sx_xlock(&sx_shrinker);
		TAILQ_FOREACH(s, &lkpi_shrinkers, next)
			pd_shrink_some(s, level);
		sx_xunlock(&sx_shrinker);
		pdos_sleep_us((uint64_t)wait * 1000000);
		ended = pdos_uptime_us();
	}
	pdos_thread_exit();
}
#else

static void
shrinker_shrink(struct shrinker *s)
{
	struct shrink_control sc;
	unsigned long can_free;
	unsigned long batch;
	unsigned long scanned = 0;
	unsigned long ret;

	can_free = s->count_objects(s, &sc);
	if (can_free <= 0)
		return;

	batch = s->batch ? s->batch : SHRINKER_BATCH;
	while (scanned <= can_free) {
		sc.nr_to_scan = batch;
		ret = s->scan_objects(s, &sc);
		if (ret == SHRINK_STOP)
			break;
		scanned += batch;
	}
}

static void
linuxkpi_vm_lowmem(void *arg __unused, int flags __unused)
{
	struct shrinker *s;

	sx_xlock(&sx_shrinker);
	TAILQ_FOREACH(s, &lkpi_shrinkers, next) {
		shrinker_shrink(s);
	}
	sx_xunlock(&sx_shrinker);
}

static eventhandler_tag lowmem_tag;
#endif

static void
linuxkpi_sysinit_shrinker(void *arg __unused)
{

	sx_init(&sx_shrinker, "lkpi-shrinker");
#ifndef __PUREDARWIN__
	lowmem_tag = EVENTHANDLER_REGISTER(vm_lowmem, linuxkpi_vm_lowmem,
	    NULL, EVENTHANDLER_PRI_FIRST);
#endif
}

static void
linuxkpi_sysuninit_shrinker(void *arg __unused)
{

	sx_destroy(&sx_shrinker);
#ifndef __PUREDARWIN__
	EVENTHANDLER_DEREGISTER(vm_lowmem, lowmem_tag);
#endif
}

SYSINIT(linuxkpi_shrinker, SI_SUB_DRIVERS, SI_ORDER_ANY,
    linuxkpi_sysinit_shrinker, NULL);
SYSUNINIT(linuxkpi_shrinker, SI_SUB_DRIVERS, SI_ORDER_ANY,
    linuxkpi_sysuninit_shrinker, NULL);
