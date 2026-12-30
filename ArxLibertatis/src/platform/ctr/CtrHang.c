/* Copyright 2026 the Arx Libertatis 3DS port authors.
 * SPDX-License-Identifier: GPL-3.0-or-later */

#include "platform/ctr/CtrHang.h"

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

#include <3ds.h>

/* All shared fields use atomic accesses, including the text: a monitor snapshot must never
 * follow an Entity/script pointer that the main thread could destroy. Only main writes snapshots.
 * 32-bit counters avoid libatomic locks on ARM11. The monitor uses its own clock and descriptor. */
#define HANG_SCOPES 64u
#define HANG_SCRIPTS 16u
#define HANG_TEXT 96u
#define HANG_SECONDS 15u

static const char * g_tags[HANG_SCOPES];
static unsigned int g_depth;
static unsigned int g_scriptDepth;
static unsigned int g_heartbeat;
static unsigned int g_stop;
static Thread g_monitor;
static int g_fd = -1;

typedef struct HangScript {

	char entity[HANG_TEXT];
	char event[HANG_TEXT];
	unsigned int overriding;
	unsigned int position;

} HangScript;

static HangScript g_scripts[HANG_SCRIPTS];

static void hangStoreText(char * dst, const char * src) {
	unsigned int i = 0;
	while(i + 1 < HANG_TEXT && src[i]) {
		__atomic_store_n(&dst[i], src[i], __ATOMIC_RELAXED);
		i++;
	}
	__atomic_store_n(&dst[i], '\0', __ATOMIC_RELEASE);
}

static void hangLoadText(char * dst, const char * src) {
	unsigned int i;
	for(i = 0; i + 1 < HANG_TEXT; i++) {
		dst[i] = __atomic_load_n(&src[i], __ATOMIC_ACQUIRE);
		if(!dst[i]) {
			return;
		}
	}
	dst[i] = '\0';
}

void ctrHangHeartbeat(void) {
	__atomic_fetch_add(&g_heartbeat, 1u, __ATOMIC_RELAXED);
}

void ctrHangScopeBegin(const char * tag) {
	unsigned int depth;
	if(threadGetCurrent() != NULL) {
		return;
	}
	depth = __atomic_load_n(&g_depth, __ATOMIC_RELAXED);
	if(depth < HANG_SCOPES) {
		__atomic_store_n(&g_tags[depth], tag, __ATOMIC_RELEASE);
	}
	__atomic_store_n(&g_depth, depth + 1, __ATOMIC_RELEASE);
}

void ctrHangScopeEnd(void) {
	if(threadGetCurrent() == NULL) {
		__atomic_fetch_sub(&g_depth, 1u, __ATOMIC_RELEASE);
	}
}

void ctrHangScriptBegin(const char * entity, const char * event, int overriding, size_t position) {
	unsigned int depth;
	if(threadGetCurrent() != NULL) {
		return;
	}
	depth = __atomic_load_n(&g_scriptDepth, __ATOMIC_RELAXED);
	if(depth < HANG_SCRIPTS) {
		HangScript * script = &g_scripts[depth];
		hangStoreText(script->entity, entity);
		hangStoreText(script->event, event);
		__atomic_store_n(&script->overriding, overriding != 0, __ATOMIC_RELAXED);
		__atomic_store_n(&script->position, (unsigned int)position, __ATOMIC_RELAXED);
	}
	__atomic_store_n(&g_scriptDepth, depth + 1, __ATOMIC_RELEASE);
}

void ctrHangScriptPosition(size_t position) {
	unsigned int depth;
	if(threadGetCurrent() != NULL) {
		return;
	}
	depth = __atomic_load_n(&g_scriptDepth, __ATOMIC_RELAXED);
	if(depth && depth <= HANG_SCRIPTS) {
		__atomic_store_n(&g_scripts[depth - 1].position, (unsigned int)position, __ATOMIC_RELAXED);
	}
}

void ctrHangScriptEnd(void) {
	if(threadGetCurrent() == NULL) {
		__atomic_fetch_sub(&g_scriptDepth, 1u, __ATOMIC_RELEASE);
	}
}

static void hangReport(unsigned int heartbeat) {
	char line[320];
	unsigned int i, depth = __atomic_load_n(&g_depth, __ATOMIC_ACQUIRE);
	int n = snprintf(line, sizeof(line), "arx: stall: no frame progress for %u s, heartbeat %u, scopes %u\n",
	                 HANG_SECONDS, heartbeat, depth);
	(void)write(g_fd, line, (size_t)n);
	for(i = 0; i < depth && i < HANG_SCOPES; i++) {
		const char * tag = __atomic_load_n(&g_tags[i], __ATOMIC_ACQUIRE);
		n = snprintf(line, sizeof(line), "arx: stall: scope %u: %.192s\n", i, tag ? tag : "?");
		(void)write(g_fd, line, (size_t)n);
	}
	depth = __atomic_load_n(&g_scriptDepth, __ATOMIC_ACQUIRE);
	for(i = 0; i < depth && i < HANG_SCRIPTS; i++) {
		char entity[HANG_TEXT], event[HANG_TEXT];
		HangScript * script = &g_scripts[i];
		hangLoadText(entity, script->entity);
		hangLoadText(event, script->event);
		n = snprintf(line, sizeof(line), "arx: stall: script %u: %s, %s, %s, byte %u\n", i, entity, event,
		             __atomic_load_n(&script->overriding, __ATOMIC_RELAXED) ? "instance" : "class",
		             __atomic_load_n(&script->position, __ATOMIC_RELAXED));
		(void)write(g_fd, line, (size_t)n);
	}
}

static void hangMonitor(void * arg) {
	unsigned int last = __atomic_load_n(&g_heartbeat, __ATOMIC_RELAXED);
	u64 changed = svcGetSystemTick();
	bool reported = false;
	(void)arg;
	while(!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) {
		unsigned int current;
		u64 now;
		svcSleepThread(250000000LL);
		current = __atomic_load_n(&g_heartbeat, __ATOMIC_RELAXED);
		now = svcGetSystemTick();
		if(current != last) {
			if(reported) {
				static const char resumed[] = "arx: stall: frame progress resumed\n";
				(void)write(g_fd, resumed, sizeof(resumed) - 1);
			}
			last = current;
			changed = now;
			reported = false;
		} else if(!reported && now - changed >= (u64)HANG_SECONDS * SYSCLOCK_ARM11) {
			hangReport(last);
			reported = true;
		}
	}
}

void ctrHangStart(void) {
	static const char header[] = "arx: stall monitor: 15 s without frame progress; loads and suspend may also appear\n";
	if(g_monitor) {
		return;
	}
	g_fd = open("sdmc:/arx-stall.txt", O_WRONLY | O_CREAT | O_TRUNC | O_SYNC, 0644);
	if(g_fd < 0) {
		return;
	}
	__atomic_store_n(&g_stop, 0u, __ATOMIC_RELEASE);
	g_monitor = threadCreate(hangMonitor, NULL, 16 * 1024, 0x3F, 2, false);
	if(!g_monitor) {
		g_monitor = threadCreate(hangMonitor, NULL, 16 * 1024, 0x3F, 0, false);
	}
	if(!g_monitor) {
		close(g_fd);
		g_fd = -1;
		return;
	}
	(void)write(g_fd, header, sizeof(header) - 1);
}

void ctrHangStop(void) {
	if(g_monitor) {
		__atomic_store_n(&g_stop, 1u, __ATOMIC_RELEASE);
		/* A blocked SD service must not make shutdown wait forever for diagnostics. */
		if(R_FAILED(threadJoin(g_monitor, 1000000000LL))) {
			return;
		}
		threadFree(g_monitor);
		g_monitor = NULL;
		close(g_fd);
		g_fd = -1;
	}
}
