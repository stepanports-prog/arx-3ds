/*
 * Copyright 2026 the Arx Libertatis 3DS port authors
 *
 * This file is part of Arx Libertatis.
 *
 * Arx Libertatis is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Arx Libertatis is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Arx Libertatis.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "platform/ctr/CtrLoadTrace.h"

#include <errno.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <3ds.h>

#include "platform/ctr/CtrSystem.h"

/*
 * Times are kept in system ticks (SYSCLOCK_ARM11, whatever the CPU clock) and only turned into milliseconds
 * for the stage line. No heap (but for the trial allocations of ctrLargestFreeKiB, which may fail) and no
 * floating point: a stage line can still be written when memory runs out.
 */

/* Scopes nested deeper are not timed (their time goes to the innermost timed one) */
#define CTR_LOAD_STACK_DEPTH 16

typedef struct CtrLoadStats {
	unsigned int calls;
	u64 units;
	u64 ticks;    /* self time of all calls */
	u64 maxTicks; /* self time of the longest call */
} CtrLoadStats;

typedef struct CtrLoadFrame {
	enum CtrLoadCounter counter;
	u64 ticks; /* self time before the last nested scope opened */
	u64 mark;  /* when the scope opened, or when its last nested scope closed */
} CtrLoadFrame;

static CtrLoadStats g_loadStats[CTR_LOAD_COUNTERS];
static CtrLoadFrame g_loadStack[CTR_LOAD_STACK_DEPTH];
static unsigned int g_loadDepth = 0;
/* Scopes opened while the stack was full: their ends must not pop the timed ones */
static unsigned int g_loadSkipped = 0;

/* After the diagnostics file is opened (constructor 101), and the end of the previous stage line */
static u64 g_loadStartTick = 0;
static u64 g_loadStageTick = 0;
static unsigned int g_loadStageFrames = 0;
/* Writing the previous stage line through to the SD card (O_SYNC): the trace's own cost */
static u64 g_loadWriteTicks = 0;
/* The last stage line, for the crash report */
static char g_loadLastStage[64] = "";
static u64 g_loadLastStageTick = 0;

static void ctrLoadTraceInit(void) __attribute__((constructor(102)));
static void ctrLoadTraceInit(void) {
	g_loadStartTick = svcGetSystemTick();
	g_loadStageTick = g_loadStartTick;
}

/* Only the main thread: libctru has no Thread object for it */
static bool ctrLoadIsMainThread(void) {
	return threadGetCurrent() == NULL;
}

void ctrLoadScopeBegin(enum CtrLoadCounter counter) {
	u64 now;
	if(!ctrLoadIsMainThread()) {
		return;
	}
	if(g_loadDepth >= CTR_LOAD_STACK_DEPTH || (unsigned int)counter >= CTR_LOAD_COUNTERS) {
		g_loadSkipped++;
		return;
	}
	now = svcGetSystemTick();
	if(g_loadDepth > 0) {
		CtrLoadFrame * parent = &g_loadStack[g_loadDepth - 1];
		parent->ticks += now - parent->mark;
	}
	g_loadStack[g_loadDepth].counter = counter;
	g_loadStack[g_loadDepth].ticks = 0;
	g_loadStack[g_loadDepth].mark = now;
	g_loadDepth++;
}

void ctrLoadScopeEnd(unsigned int units) {
	u64 now, ticks;
	CtrLoadFrame * frame;
	CtrLoadStats * stats;
	if(!ctrLoadIsMainThread()) {
		return;
	}
	if(g_loadSkipped > 0) {
		/* The scopes skipped on a full stack are the innermost ones, so they are the first to close */
		g_loadSkipped--;
		return;
	}
	if(g_loadDepth == 0) {
		return;
	}
	now = svcGetSystemTick();
	g_loadDepth--;
	frame = &g_loadStack[g_loadDepth];
	ticks = frame->ticks + (now - frame->mark);
	stats = &g_loadStats[frame->counter];
	stats->calls++;
	stats->units += units;
	stats->ticks += ticks;
	if(ticks > stats->maxTicks) {
		stats->maxTicks = ticks;
	}
	if(g_loadDepth > 0) {
		g_loadStack[g_loadDepth - 1].mark = now;
	}
}

/* Rounded to the nearest millisecond */
static unsigned int ctrLoadTicksToMs(u64 ticks) {
	return (unsigned int)((ticks * 1000u + (u64)SYSCLOCK_ARM11 / 2u) / (u64)SYSCLOCK_ARM11);
}

static unsigned int ctrLoadKiB(u64 bytes) {
	return (unsigned int)((bytes + 512u) / 1024u);
}

/* Limit of sbrk(), set by libctru at startup (libsysbase): the heap can grow up to it */
extern char * fake_heap_end;

/* Granularity of the largest free block */
#define CTR_LARGEST_FREE_STEP (64u * 1024u)

/*
 * Binary search with trial allocations: a malloc() that does not fit returns NULL (newlib's malloc only takes
 * memory with sbrk, it neither faults nor maps more), and one that fits is freed at once - if it had to grow
 * the heap, free() gives the tail back with sbrk(-n). About 11 probes for 64 MiB. The heap is only taken for
 * that moment, so this works when memory runs out (errno is kept). For that moment a probe that fits holds
 * nearly all of the largest free block, so a malloc() of another thread (sound) could fail: the stage lines
 * only probe at a few stages (ctrLoadProbeStage).
 *
 * malloc and free are called through volatile pointers: GCC knows them as builtins and removed a malloc whose
 * result only went to free() and to a test for NULL, as if it always succeeded. The search then gave the upper
 * bound (all free memory plus the room to grow), never a real block size: hw, castle and level11 crashes
 * reported "largest free 21184 KiB" (more than the 20027 KiB free in the arena) for a 2 MiB request that failed
 * (decisions/0005-bringup-bugs.md).
 */
typedef void * (*CtrMallocFn)(size_t size);
typedef void (*CtrFreeFn)(void * memory);
static CtrMallocFn volatile g_probeMalloc = malloc;
static CtrFreeFn volatile g_probeFree = free;

unsigned int ctrHeapRoomKiB(void) {
	/* sbrk(0) only returns the current end of the heap, it cannot fail */
	const uintptr_t top = (uintptr_t)sbrk(0);
	const uintptr_t end = (uintptr_t)fake_heap_end;
	return end > top ? (unsigned int)((end - top) / 1024u) : 0u;
}

unsigned int ctrLargestFreeKiB(void) {
	int savedErrno = errno;
	struct mallinfo mi;
	uintptr_t top, end;
	size_t bound;
	unsigned int low, high, mid;
	void * probe;
	if(!ctrLoadIsMainThread()) {
		return 0;
	}
	/* Upper bound: all free memory inside the heap and what sbrk() can still add above it */
	mi = mallinfo();
	bound = mi.fordblks;
	/* sbrk(0) only returns the current end of the heap, it cannot fail */
	top = (uintptr_t)sbrk(0);
	end = (uintptr_t)fake_heap_end;
	if(end > top) {
		bound += (size_t)(end - top);
	}
	low = 0;
	high = (unsigned int)(bound / CTR_LARGEST_FREE_STEP);
	while(low < high) {
		mid = low + (high - low + 1u) / 2u;
		probe = g_probeMalloc((size_t)mid * CTR_LARGEST_FREE_STEP);
		if(probe != NULL) {
			g_probeFree(probe);
			low = mid;
		} else {
			high = mid - 1u;
		}
	}
	errno = savedErrno;
	return low * (CTR_LARGEST_FREE_STEP / 1024u);
}

/* Stages whose line also has the largest free block: before a level or a save is loaded, and at startup */
static bool ctrLoadProbeStage(const char * name) {
	static const char * const stages[] = {
		"level: begin", "level: save load begin", "start: game init done", "start: first menu frame rendered"
	};
	unsigned int i;
	for(i = 0; i < sizeof(stages) / sizeof(stages[0]); i++) {
		if(strcmp(name, stages[i]) == 0) {
			return true;
		}
	}
	return false;
}

void ctrLoadStage(const char * name) {
	char line[900];
	char heap[64];
	u64 now, writeStart, written;
	unsigned int frames, heapUsed, heapArena, linearFree;
	struct mallinfo mi;
	const CtrLoadStats * s = g_loadStats;
	if(!ctrLoadIsMainThread()) {
		return;
	}
	now = svcGetSystemTick();
	frames = ctrFrameCount();
	mi = mallinfo();
	heapUsed = (unsigned int)(mi.uordblks / 1024);
	/* All the heap taken from the system so far: arena - used is free inside it (fragmentation) */
	heapArena = (unsigned int)(mi.arena / 1024);
	if(ctrLoadProbeStage(name)) {
		/* After mallinfo(): a probe that grew the heap may have trimmed it on free() */
		snprintf(heap, sizeof(heap), "(arena %u KiB, largest free %u KiB)", heapArena, ctrLargestFreeKiB());
	} else {
		snprintf(heap, sizeof(heap), "(arena %u KiB)", heapArena);
	}
	linearFree = (unsigned int)(linearSpaceFree() / 1024);
	snprintf(line, sizeof(line),
	         "load: %s +%u ms (t %u ms, frames %u, prev write %u ms)"
	         ", read %u x %u KiB %u ms (max %u)"
	         ", inflate %u x %u KiB %u ms (max %u)"
	         ", file %u x %u KiB %u ms (max %u)"
	         ", decode %u x %u texels %u ms (max %u)"
	         ", pad %u x %u texels %u ms (max %u)"
	         ", tile %u x %u texels %u ms (max %u)"
	         ", find %u %u ms"
	         ", glyphs %u %u ms"
	         ", script %u x %u KiB %u ms (max %u)"
	         ", ftl %u %u ms (max %u)"
	         ", heap used %u KiB %s, linear free %u KiB",
	         name, ctrLoadTicksToMs(now - g_loadStageTick), ctrLoadTicksToMs(now - g_loadStartTick),
	         frames - g_loadStageFrames, ctrLoadTicksToMs(g_loadWriteTicks),
	         s[CTR_LOAD_PAK_READ].calls, ctrLoadKiB(s[CTR_LOAD_PAK_READ].units),
	         ctrLoadTicksToMs(s[CTR_LOAD_PAK_READ].ticks), ctrLoadTicksToMs(s[CTR_LOAD_PAK_READ].maxTicks),
	         s[CTR_LOAD_PAK_INFLATE].calls, ctrLoadKiB(s[CTR_LOAD_PAK_INFLATE].units),
	         ctrLoadTicksToMs(s[CTR_LOAD_PAK_INFLATE].ticks), ctrLoadTicksToMs(s[CTR_LOAD_PAK_INFLATE].maxTicks),
	         s[CTR_LOAD_FILE_READ].calls, ctrLoadKiB(s[CTR_LOAD_FILE_READ].units),
	         ctrLoadTicksToMs(s[CTR_LOAD_FILE_READ].ticks), ctrLoadTicksToMs(s[CTR_LOAD_FILE_READ].maxTicks),
	         s[CTR_LOAD_IMAGE_DECODE].calls, (unsigned int)s[CTR_LOAD_IMAGE_DECODE].units,
	         ctrLoadTicksToMs(s[CTR_LOAD_IMAGE_DECODE].ticks), ctrLoadTicksToMs(s[CTR_LOAD_IMAGE_DECODE].maxTicks),
	         s[CTR_LOAD_TEX_PAD].calls, (unsigned int)s[CTR_LOAD_TEX_PAD].units,
	         ctrLoadTicksToMs(s[CTR_LOAD_TEX_PAD].ticks), ctrLoadTicksToMs(s[CTR_LOAD_TEX_PAD].maxTicks),
	         s[CTR_LOAD_TEX_TILE].calls, (unsigned int)s[CTR_LOAD_TEX_TILE].units,
	         ctrLoadTicksToMs(s[CTR_LOAD_TEX_TILE].ticks), ctrLoadTicksToMs(s[CTR_LOAD_TEX_TILE].maxTicks),
	         s[CTR_LOAD_TEX_FIND].calls, ctrLoadTicksToMs(s[CTR_LOAD_TEX_FIND].ticks),
	         s[CTR_LOAD_FONT_GLYPHS].calls, ctrLoadTicksToMs(s[CTR_LOAD_FONT_GLYPHS].ticks),
	         s[CTR_LOAD_SCRIPT].calls, ctrLoadKiB(s[CTR_LOAD_SCRIPT].units),
	         ctrLoadTicksToMs(s[CTR_LOAD_SCRIPT].ticks), ctrLoadTicksToMs(s[CTR_LOAD_SCRIPT].maxTicks),
	         s[CTR_LOAD_FTL].calls, ctrLoadTicksToMs(s[CTR_LOAD_FTL].ticks),
	         ctrLoadTicksToMs(s[CTR_LOAD_FTL].maxTicks),
	         heapUsed, heap, linearFree);
	writeStart = svcGetSystemTick();
	ctrTraceEvent(line);
	written = svcGetSystemTick();
	g_loadWriteTicks = written - writeStart;
	memset(g_loadStats, 0, sizeof(g_loadStats));
	/* Writing the line (through to the SD card) belongs to no stage and to no open scope */
	if(g_loadDepth > 0) {
		g_loadStack[g_loadDepth - 1].mark += written - now;
	}
	g_loadStageTick = written;
	g_loadStageFrames = frames;
	snprintf(g_loadLastStage, sizeof(g_loadLastStage), "%s", name);
	g_loadLastStageTick = written;
}

void ctrLoadDescribe(char * buffer, unsigned int size) {
	static const char * const names[CTR_LOAD_COUNTERS] = {
		"read", "inflate", "file", "decode", "pad", "tile", "find", "glyphs", "script", "ftl"
	};
	unsigned int length, i;
	if(size == 0) {
		return;
	}
	if(g_loadLastStage[0] != '\0') {
		snprintf(buffer, size, "last load stage '%s' %u ms ago, open scopes:", g_loadLastStage,
		         ctrLoadTicksToMs(svcGetSystemTick() - g_loadLastStageTick));
	} else {
		snprintf(buffer, size, "no load stage yet, open scopes:");
	}
	for(i = 0; i < g_loadDepth; i++) {
		length = (unsigned int)strlen(buffer);
		snprintf(buffer + length, size - length, " %s", names[g_loadStack[i].counter]);
	}
	length = (unsigned int)strlen(buffer);
	if(g_loadDepth == 0) {
		snprintf(buffer + length, size - length, " none");
	} else if(g_loadSkipped > 0) {
		snprintf(buffer + length, size - length, " (+%u deeper)", g_loadSkipped);
	}
}
