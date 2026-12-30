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

#include "platform/ctr/CtrSystem.h"

#include "Configure.h"

#include <fcntl.h>
#include <malloc.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <3ds.h>
#include <citro3d.h>

#if ARX_HAVE_OPENAL
/* alcCtrTakeMixStats: statistics of the openal-soft-ctr mixer thread (tools/3ds/openal-soft-ctr, decisions/0007).
 * Weak, so that the game still links against an older build of the library, for comparisons. */
#include <al.h>
#include <alc.h>
#include <alext.h>
#pragma weak alcCtrTakeMixStats
#endif

#include "platform/ctr/CtrLoadTrace.h"
#include "platform/ctr/CtrHang.h"
#include "platform/ctr/shaders/textured_shbin.h"
#include "platform/ctr/shaders/world_shbin.h"

/* Self-check switch (0 by default, -DARX_CPU_SELFCHECK=1 in the C and C++ flags turns it on everywhere): here it checks
 * the deferred screen clears (ctrIssueClears) and the state at an early frame start (ctrTryEnsureFrame) */
#ifndef ARX_CPU_SELFCHECK
#define ARX_CPU_SELFCHECK 0
#endif

/* Standard framebuffer copy used for the screens (libctru examples) */
#define CTR_DISPLAY_TRANSFER_FLAGS (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

static touchPosition g_touch;
static bool g_touching = false;

/*
 * Split of the application memory between the heap (malloc) and the linear heap (textures, vertex buffers, command
 * buffers: linearAlloc), chosen at startup from what the system actually gives (decisions/0026, 0008):
 * - CIA on a New 3DS, SystemModeExt 178MB (arx.rsf): about 171 MiB free after the image -> linear 72 MiB, heap ~99.
 *   Linear: level11 needed 27 MiB of scene/entity textures (a fifth of them halved) + 7 MiB of room vertex buffers +
 *   the 6 MiB reserve (0026) + ~5 MiB of pools; full-size textures with mip levels are ~+40%, ~58 MiB in all.
 *   Heap: peak 58 MiB used + the 4 MiB texture pad buffer + fragmentation (20 MiB free in pieces at the castle crash).
 * - .3dsx from the Homebrew Launcher (it cannot change the system mode) and the 124 MB mode: ~117 MiB free ->
 *   linear 40 MiB, heap ~77 MiB, as before.
 * The texture budgets (CtrTexture.cpp: halving below a free amount, eviction, reserve) follow the free linear memory,
 * not these sizes.
 */
#define CTR_MIB (1024u * 1024u)
#define CTR_LINEAR_HEAP_SMALL (40u * CTR_MIB)
#define CTR_LINEAR_HEAP_LARGE (72u * CTR_MIB)
#define CTR_HEAP_MIN_LARGE (90u * CTR_MIB)
u32 __ctru_linear_heap_size = CTR_LINEAR_HEAP_SMALL;

/* libctru (libsysbase/system) state set here as its own __system_allocateHeaps does */
extern u32 __ctru_heap;
extern u32 __ctru_heap_size;
extern u32 __ctru_linear_heap;
extern char * fake_heap_start;
extern char * fake_heap_end;

/* Free application memory found at startup (for the trace) */
static u32 g_appMemoryFree = 0;

/*
 * Replaces libctru's weak __system_allocateHeaps (2.7.0, same steps: commit limit of the process minus what is in use,
 * heap at OS_HEAP_AREA_BEGIN, linear heap, the mappable area, newlib's sbrk bounds), only the split differs. Runs
 * before the static constructors and before main: no heap, no trace yet.
 */
void __system_allocateHeaps(void) {
	Handle reslimit = 0;
	s64 maxCommit = 0, currentCommit = 0;
	ResourceLimitType reslimitType = RESLIMIT_COMMIT;
	u32 remaining;
	if(R_FAILED(svcGetResourceLimit(&reslimit, CUR_PROCESS_HANDLE))) {
		svcBreak(USERBREAK_PANIC);
	}
	svcGetResourceLimitLimitValues(&maxCommit, reslimit, &reslimitType, 1);
	svcGetResourceLimitCurrentValues(&currentCommit, reslimit, &reslimitType, 1);
	svcCloseHandle(reslimit);
	remaining = (u32)(maxCommit - currentCommit) & ~0xFFFu;
	/* The commit limit can exceed the physical APPLICATION region: with SystemModeExt 178MB ("dev1") the retail New 3DS
	 * XL granted the commit but the linear allocation then failed (svcBreak here, 20.10); split what the region has */
	{
		u32 regionFree = (u32)osGetMemRegionFree(MEMREGION_APPLICATION) & ~0xFFFu;
		if(regionFree != 0 && regionFree < remaining) {
			remaining = regionFree;
		}
	}
	g_appMemoryFree = remaining;
	__ctru_linear_heap_size = (remaining >= CTR_LINEAR_HEAP_LARGE + CTR_HEAP_MIN_LARGE) ? CTR_LINEAR_HEAP_LARGE
	                                                                                     : CTR_LINEAR_HEAP_SMALL;
	if(__ctru_linear_heap_size >= remaining) {
		svcBreak(USERBREAK_PANIC);
	}
	__ctru_heap_size = remaining - __ctru_linear_heap_size;
	if(R_FAILED(svcControlMemory(&__ctru_heap, OS_HEAP_AREA_BEGIN, 0x0, __ctru_heap_size, MEMOP_ALLOC,
	                             MEMPERM_READ | MEMPERM_WRITE))) {
		svcBreak(USERBREAK_PANIC);
	}
	if(R_FAILED(svcControlMemory(&__ctru_linear_heap, 0x0, 0x0, __ctru_linear_heap_size, MEMOP_ALLOC_LINEAR,
	                             MEMPERM_READ | MEMPERM_WRITE))) {
		svcBreak(USERBREAK_PANIC);
	}
	mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
	fake_heap_start = (char *)__ctru_heap;
	fake_heap_end = fake_heap_start + __ctru_heap_size;
}

/* The 3dsx default main-thread stack is 32 KiB; the engine's load paths need far more (SP underflow seen at frame 600) */
u32 __stacksize__ = 512 * 1024;

static bool g_cstickReady = false; /* C-Stick (irrst) available */
static bool g_fsReady = false;
/* The console has the wide mode of the top screen (every model but the Old 2DS, see ctrCheckModel) */
static bool g_wideSupported = true;

/* fsInit() is enough for the sdmc: paths used here; archiveMountSdmc() raises a break in this emulator */
static bool ctrFsInit(void) {
	if(!g_fsReady) {
		if(R_FAILED(fsInit())) {
			return false;
		}
		g_fsReady = true;
	}
	return true;
}

/*
 * Hardware diagnostics in sdmc:/arx-debug.txt (decisions/0005-bringup-bugs.md): initialization failures,
 * overflows of the per-frame pools, abort() and a periodic frame summary. The engine's own log is arx.log.
 */
static int g_debugFd = -1;

/* One line, written with FS_WRITE_FLUSH (O_SYNC): it is on the SD card when this returns, even if the console
 * is switched off after a hang. No heap is used (the formats have no floating point), so abort() after
 * running out of memory still gets logged. */
static void ctrDebugLog(const char * format, ...) __attribute__((format(printf, 1, 2)));
static void ctrDebugLog(const char * format, ...) {
	char line[1024]; /* the frame summary line is about 915 characters long (about 960 at most in practice) */
	va_list args;
	int length;
	if(g_debugFd < 0) {
		return;
	}
	va_start(args, format);
	length = vsnprintf(line, sizeof(line) - 1, format, args);
	va_end(args);
	if(length < 0) {
		return;
	}
	if(length > (int)sizeof(line) - 2) {
		length = (int)sizeof(line) - 2;
	}
	line[length++] = '\n';
	(void)write(g_debugFd, line, (size_t)length);
}

void ctrTraceEvent(const char * event) {
	ctrDebugLog("arx: %s", event);
}

/* Last user code of the process: main has returned (or exit() was called) and the C++ static destructors have
 * run; what follows is libctru's __appExit (the APT close handshake with the HOME menu) and svcExitProcess.
 * Registered before the static constructors, so it runs after every destructor they register. */
static void ctrOnExit(void) {
	ctrTraceEvent("exit");
}

/* Heap in use (malloc) and free linear memory (textures, vertex pool, command buffer), in KiB */
static void ctrMemoryKiB(unsigned int * heapUsed, unsigned int * linearFree) {
	struct mallinfo mi = mallinfo();
	*heapUsed = (unsigned int)(mi.uordblks / 1024);
	*linearFree = (unsigned int)(linearSpaceFree() / 1024);
}

/* System ticks (svcGetSystemTick, SYSCLOCK_ARM11 per second) to whole and to tenths of milliseconds, rounded */
static unsigned int ctrTicksMs(u64 ticks) {
	return (unsigned int)((ticks * 1000u + SYSCLOCK_ARM11 / 2) / SYSCLOCK_ARM11);
}

static unsigned int ctrTicksTenthsMs(u64 ticks) {
	return (unsigned int)((ticks * 10000u + SYSCLOCK_ARM11 / 2) / SYSCLOCK_ARM11);
}

/*
 * Crash report (decisions/0005-bringup-bugs.md, "Диагностика abort()"). An abort() leaves no Luma dump, and the
 * engine's log (arx.log) is flushed once a frame, so the cause has to be written here, synchronously.
 */

/* The last log messages of level Warning and above, oldest first from g_logNext (ctrLogRecord) */
#define CTR_LOG_RING_SIZE 16
#define CTR_LOG_RING_LINE 256
static char g_logRing[CTR_LOG_RING_SIZE][CTR_LOG_RING_LINE];
static unsigned int g_logNext = 0;
static unsigned int g_logCount = 0;

void ctrLogRecord(char level, const char * file, int line, const char * text, unsigned int length) {
	char * entry = g_logRing[g_logNext];
	int prefix;
	unsigned int i;
	prefix = snprintf(entry, CTR_LOG_RING_LINE, "%c %s:%d: ", level, file ? file : "?", line);
	if(prefix < 0) {
		entry[0] = '\0';
		prefix = 0;
	} else if(prefix >= CTR_LOG_RING_LINE) {
		prefix = CTR_LOG_RING_LINE - 1;
	}
	if(length > (unsigned int)(CTR_LOG_RING_LINE - 1 - prefix)) {
		length = (unsigned int)(CTR_LOG_RING_LINE - 1 - prefix);
	}
	/* One trace line per message */
	for(i = 0; i < length; i++) {
		char c = text[i];
		entry[prefix + (int)i] = (c == '\n' || c == '\r') ? ' ' : c;
	}
	entry[prefix + (int)length] = '\0';
	g_logNext = (g_logNext + 1) % CTR_LOG_RING_SIZE;
	if(g_logCount < CTR_LOG_RING_SIZE) {
		g_logCount++;
	}
}

/* Main thread stack: an address near its top (a local of the first constructor), the end of the stack scan */
static uintptr_t g_mainStackTop = 0;

/* Code: from _init (right after crt0) to _fini, the .fini section at the end of .text (devkitARM's 3dsx.ld) */
extern void _init(void);
extern void _fini(void);

/* Words on the main thread's stack, from the caller's frame up, that point into the code: return addresses and
 * saved lr values (the exception unwinder copies the thrower's registers onto the stack too). No symbols on the
 * console; arm-none-eabi-addr2line -f -C -i -e arx.elf turns them into functions and lines. */
#define CTR_STACK_SCAN_WORDS 16384u /* 64 KiB */
#define CTR_STACK_SCAN_FOUND 32u
static void ctrCrashScanStack(void) {
	char line[CTR_STACK_SCAN_FOUND * 11 + 64];
	volatile uintptr_t marker = 0;
	volatile uintptr_t * markerAddress = &marker;
	const uintptr_t * word = (const uintptr_t *)(uintptr_t)markerAddress;
	const uintptr_t * end;
	uintptr_t textBegin = (uintptr_t)_init, textEnd = (uintptr_t)_fini;
	unsigned int found = 0, length;
	if(threadGetCurrent() != NULL || g_mainStackTop == 0 || (uintptr_t)word >= g_mainStackTop) {
		ctrDebugLog("arx: crash: stack scan skipped (not the main thread)");
		return;
	}
	end = (const uintptr_t *)g_mainStackTop;
	if((uintptr_t)(end - word) > CTR_STACK_SCAN_WORDS) {
		end = word + CTR_STACK_SCAN_WORDS;
	}
	length = (unsigned int)snprintf(line, sizeof(line), "arx: crash: code addresses on the stack from sp 0x%08lx:",
	                                (unsigned long)(uintptr_t)word);
	for(; word < end && found < CTR_STACK_SCAN_FOUND; word++) {
		uintptr_t value = *word;
		if(value >= textBegin && value < textEnd) {
			length += (unsigned int)snprintf(line + length, sizeof(line) - length, " %08lx", (unsigned long)value);
			found++;
		}
	}
	ctrDebugLog("%s", line);
}

void ctrCrashReport(const char * reason, const void * caller) {
	static volatile int reported = 0;
	char buffer[512], trace[512];
	unsigned int i, heapUsed, linearFree;
	Thread thread = threadGetCurrent();
	if(reported) {
		return;
	}
	reported = 1;
	ctrMemoryKiB(&heapUsed, &linearFree);
	if(thread == NULL) {
		snprintf(buffer, sizeof(buffer), "main thread");
	} else {
		snprintf(buffer, sizeof(buffer), "thread handle 0x%08lx", (unsigned long)threadGetHandle(thread));
	}
	ctrDebugLog("arx: crash: %s on the %s, called from %08lx, frame %u, heap used %u KiB, linear free %u KiB", reason,
	            buffer, (unsigned long)(uintptr_t)caller, ctrFrameCount(), heapUsed, linearFree);
	ctrLoadDescribe(buffer, sizeof(buffer));
	ctrDebugLog("arx: crash: %s", buffer);
	if(g_logCount == 0) {
		ctrDebugLog("arx: crash: no warnings or errors logged");
	}
	for(i = 0; i < g_logCount; i++) {
		unsigned int index = (g_logNext + CTR_LOG_RING_SIZE - g_logCount + i) % CTR_LOG_RING_SIZE;
		ctrDebugLog("arx: crash: log %u/%u: %s", i + 1, g_logCount, g_logRing[index]);
	}
	/* An exception's throw has a backtrace. Otherwise only a heuristic: newlib's abort() and raise() have no unwind
	 * tables, so no walk gets out of the hook */
	if(ctrCrashThrowTrace(trace, sizeof(trace)) > 0) {
		ctrDebugLog("arx: crash: backtrace of the throw%s", trace);
	} else {
		ctrCrashScanStack();
	}
	/* Demangling the type may allocate */
	ctrCrashDescribeException();
	/* Last, after every line that needs nothing of the heap: whether an allocation failed for want of memory or for
	 * want of one free block that large. The probes allocate (ctrLargestFreeKiB, main thread only: 0 on others),
	 * which a corrupted heap may not survive. */
	{
		struct mallinfo mi = mallinfo();
		ctrDebugLog("arx: crash: heap arena %u KiB, used %u KiB, free in the arena %u KiB, room to grow %u KiB, "
		            "largest free %u KiB", (unsigned int)(mi.arena / 1024), (unsigned int)(mi.uordblks / 1024),
		            (unsigned int)(mi.fordblks / 1024), ctrHeapRoomKiB(), ctrLargestFreeKiB());
	}
}

/* abort() (an uncaught exception such as std::bad_alloc ends here) exits once the handler returns. Signal
 * handlers are per thread in newlib/libctru (struct _reent): only aborts of the main thread get here; an uncaught
 * exception on another thread is reported by the std::terminate() handler (CtrCrash.cpp). */
static void ctrOnAbort(int sig) {
	unsigned int heapUsed, linearFree;
	(void)sig;
	ctrMemoryKiB(&heapUsed, &linearFree);
	ctrDebugLog("arx: abort(), heap used %u KiB, linear free %u KiB", heapUsed, linearFree);
	ctrCrashReport("abort()", __builtin_return_address(0));
}

/* newlib's assert() (libctru, citro3d, the C libraries; the engine's own arx_assert is compiled out without
 * ARX_DEBUG) prints to stderr, which goes nowhere here. Replaces the libc one at link time. */
void __assert_func(const char * file, int line, const char * function, const char * expression) __attribute__((noreturn));
void __assert_func(const char * file, int line, const char * function, const char * expression) {
	ctrDebugLog("arx: assert failed: %s:%d: %s: %s", file ? file : "?", line, function ? function : "?",
	            expression ? expression : "?");
	ctrCrashReport("assert()", __builtin_return_address(0));
	abort();
}

/* Before the C++ static constructors: every run starts a fresh file, and abort() is caught from the start */
static void ctrDiagnosticsInit(void) __attribute__((constructor(101)));
static void ctrDiagnosticsInit(void) {
	volatile int marker = 0;
	volatile int * markerAddress = &marker;
	g_mainStackTop = (uintptr_t)markerAddress;
	if(ctrFsInit()) {
		g_debugFd = open("sdmc:/arx-debug.txt", O_WRONLY | O_CREAT | O_TRUNC | O_SYNC, 0644);
	}
	signal(SIGABRT, ctrOnAbort);
	ctrCrashInstall();
	atexit(ctrOnExit);
}

/*
 * CPU clock estimate for the trace: a loop of dependent integer additions, one cycle each on the ARM11, timed with
 * the system tick, which counts at SYSCLOCK_ARM11 (268 MHz) whatever the CPU clock. About 804 on a New 3DS with the
 * speedup, 268 without it. The shortest of three runs (0.3 ms each at 804 MHz), so that a preemption does not count.
 */
#define CTR_CPU_LOOP_ITERATIONS 4000u
#define CTR_CPU_LOOP_CYCLES 66u /* per iteration: 64 additions, the counter and the taken branch */
static unsigned int ctrMeasureCpuMHz(void) {
	u64 best = ~(u64)0;
	int run;
	for(run = 0; run < 3; run++) {
		unsigned int count = CTR_CPU_LOOP_ITERATIONS, sum = 0;
		u64 start = svcGetSystemTick(), ticks;
		__asm__ volatile(
			"1:\n\t"
			".rept 64\n\t"
			"add %1, %1, #1\n\t"
			".endr\n\t"
			"subs %0, %0, #1\n\t"
			"bne 1b\n\t"
			: "+r"(count), "+r"(sum) : : "cc");
		ticks = svcGetSystemTick() - start;
		if(ticks < best) {
			best = ticks;
		}
	}
	return (best != 0) ? (unsigned int)((u64)CTR_CPU_LOOP_ITERATIONS * CTR_CPU_LOOP_CYCLES * (SYSCLOCK_ARM11 / 1000u) / best / 1000u)
	                   : 0;
}

/* Console model for the trace. The wide mode of the top screen does not work on an Old 2DS (libctru's gfx.h); if
 * the model cannot be read, the mode is assumed to work. */
static void ctrCheckModel(void) {
	static const char * const names[] = { "3DS", "3DS XL", "New 3DS", "2DS", "New 3DS XL", "New 2DS XL" };
	u8 model = 0;
	Result result = cfguInit();
	if(R_SUCCEEDED(result)) {
		result = CFGU_GetSystemModel(&model);
		cfguExit();
	}
	if(R_FAILED(result)) {
		ctrDebugLog("arx: console model unknown (cfg:u 0x%08lx), wide top screen assumed available", (unsigned long)result);
		return;
	}
	g_wideSupported = model != CFG_MODEL_2DS;
	ctrDebugLog("arx: console model %u (%s), wide top screen %s", (unsigned int)model,
	            model < sizeof(names) / sizeof(names[0]) ? names[model] : "unknown", g_wideSupported ? "available" : "not available");
}

bool ctrSystemInit(void) {
	bool new3ds = false;
	Result ptmSysm, cpuConfig = 0;
	/* New 3DS: 804 MHz and the L2 cache instead of the Old 3DS 268 MHz. libctru does it through ptm:sysm and keeps
	 * no result (osSetSpeedupEnable silently does nothing if the service is not accessible), so the same calls are
	 * repeated here for the trace, along with a measurement of the clock. The CIA's exheader asks for 804 MHz and
	 * the L2 cache from the start of the process as well (tools/3ds/arx.rsf). */
	osSetSpeedupEnable(true);
	APT_CheckNew3DS(&new3ds);
	ptmSysm = ptmSysmInit();
	if(R_SUCCEEDED(ptmSysm)) {
		if(new3ds) {
			cpuConfig = PTMSYSM_ConfigureNew3DSCPU(3);
		}
		ptmSysmExit();
	}
	ctrDebugLog("arx: cpu ~%u MHz, New 3DS %s, speedup: ptm:sysm 0x%08lx, New 3DS CPU config 0x%08lx", ctrMeasureCpuMHz(),
	            new3ds ? "yes" : "no", (unsigned long)ptmSysm, (unsigned long)cpuConfig);
	ctrCheckModel();
	ctrDebugLog("arx: app memory: region %lu KiB, free at start %lu KiB -> heap %lu KiB, linear %lu KiB",
	            (unsigned long)(osGetMemRegionSize(MEMREGION_APPLICATION) / 1024u), (unsigned long)(g_appMemoryFree / 1024u),
	            (unsigned long)(__ctru_heap_size / 1024u), (unsigned long)(__ctru_linear_heap_size / 1024u));
	ctrFsInit();
	/* C-Stick of the New 3DS; fails harmlessly on an Old 3DS */
	g_cstickReady = R_SUCCEEDED(irrstInit());
	/* No consoleInit: it would switch the top screen to RGB565 while the frames are RGB8 */
	gfxInitDefault();
	/* C3D_FrameSplit does not free command space: the whole frame must fit, so 4x the default */
	if(!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4)) {
		ctrDebugLog("arx: C3D_Init failed, linear free %u KiB", (unsigned int)(linearSpaceFree() / 1024));
		return false;
	}
	/* W-buffer: the stored depth is -z_clip (clamped to 0..1), linear in view space with the engine's D3D-style
	 * projection (w = z_view), 1 at the near plane and 0 at the far one; the vertices the CPU maps with w = 1 keep
	 * the depth 1 - z they had with the default Z-buffer. Needed by the hardware fog, whose LUT is indexed by the
	 * stored depth (decisions/0014-w-buffer-fog.md). */
	C3D_DepthMap(false, -1.0f, 0.0f);
	ctrHangStart();
	return true;
}

void ctrSystemExit(void) {
	ctrGyroSetEnabled(false);
	ctrHangStop();
	ctrTraceEvent("shutdown: gfx");
	/* Safe with a frame still open (normally none is: the window only announces the next one, see ctrBeginFrame) and
	 * after an exit from the HOME menu:
	 * C3D_Fini only waits while GPU work is in flight, and no frame is submitted once the exit was requested;
	 * gfxExit waits for a VBlank only while the application holds the GPU right */
	C3D_Fini();
	gfxExit();
}

/* APT asked the application to quit (latched): no more frames, see ctrSystemRunning */
static bool g_exitRequested = false;

bool ctrSystemRunning(void) {
	if(!g_exitRequested && !aptMainLoop()) {
		g_exitRequested = true;
		ctrTraceEvent("apt: close requested");
	}
	return !g_exitRequested;
}

void ctrSetCurrentThreadPriority(int priority) {
	svcSetThreadPriority(CUR_THREAD_HANDLE, priority);
}

static unsigned int g_held = 0, g_down = 0, g_up = 0;
static circlePosition g_circle;
static circlePosition g_cstick;

unsigned int ctrButtonsHeld(void) { return g_held; }
unsigned int ctrButtonsDown(void) { return g_down; }
unsigned int ctrButtonsUp(void) { return g_up; }
void ctrCirclePad(int * x, int * y) { *x = g_circle.dx; *y = g_circle.dy; }
void ctrCStick(int * x, int * y) { *x = g_cstick.dx; *y = g_cstick.dy; }

/* Gyroscope (bow aiming, see bowGyroLook in Core.cpp): on only while used */
static bool g_gyroEnabled = false;
static u64 g_gyroEnabledTime = 0; /* osGetTime of the switch on */
static float g_gyroRawPerDps = 0.f;

void ctrGyroSetEnabled(bool enabled) {
	if(enabled == g_gyroEnabled) {
		return;
	}
	if(enabled) {
		Result res = HIDUSER_EnableGyroscope();
		if(R_FAILED(res)) {
			ctrDebugLog("arx: gyroscope on failed 0x%08lx", (unsigned long)res);
			return;
		}
		if(g_gyroRawPerDps <= 0.f) {
			/* Despite its name the call returns raw units per degree per second: 14.375 on the hardware (the
			 * hwtest of Citra/Azahar, the sensitivity of the ITG-3200 family). Below 1 it would be the inverse. */
			float coefficient = 0.f;
			if(R_SUCCEEDED(HIDUSER_GetGyroscopeRawToDpsCoefficient(&coefficient)) && coefficient > 0.f) {
				g_gyroRawPerDps = coefficient < 1.f ? 1.f / coefficient : coefficient;
			} else {
				g_gyroRawPerDps = 14.375f;
			}
			ctrDebugLog("arx: gyroscope %.3f raw per dps", (double)g_gyroRawPerDps);
		}
		g_gyroEnabledTime = osGetTime();
	} else {
		HIDUSER_DisableGyroscope();
	}
	g_gyroEnabled = enabled;
}

/* The zero rate offset of the sensor (a few degrees per second, more than the dead zone of bowGyroLook): learned
 * while the console is held still and kept over the switch offs, since it only drifts slowly with the temperature.
 * Still means a steady reading (every sample near the recent mean), not a reading near the current offset: with
 * the latter a first offset off by more than the threshold was never corrected and the view drifted (0.3.24). */
static float g_gyroBias[3] = { 0.f, 0.f, 0.f };
static float g_gyroMean[3] = { 0.f, 0.f, 0.f }; /* recent mean of the raw rates */
static u64 g_gyroBiasTime = 0; /* osGetTime of the last sample used, 0 before the first */
static float g_gyroStill = 0.f; /* seconds the reading has been steady */
static float g_gyroBiasLearned = 0.f; /* seconds of offset learning so far, the fast start ends after one */

static void ctrGyroTrackBias(const float r[3]) {
	u64 now = osGetTime();
	if(g_gyroBiasTime == 0) {
		for(int i = 0; i < 3; i++) {
			g_gyroMean[i] = r[i];
			/* Taken as a start only when plausible for a console at rest: a hand already turning is not an offset */
			g_gyroBias[i] = fabsf(r[i]) < 10.f ? r[i] : 0.f;
		}
		g_gyroBiasTime = now;
		return;
	}
	u64 elapsed = now - g_gyroBiasTime;
	g_gyroBiasTime = now;
	float seconds = (float)(elapsed < 100 ? elapsed : 100) / 1000.f;
	float meanK = seconds / 0.3f;
	if(meanK > 1.f) {
		meanK = 1.f;
	}
	bool fastStart = g_gyroBiasLearned < 1.f;
	/* A deliberate turn changes its rate (rejected by the steadiness) or is fast (rejected by the distance to the
	 * offset); after the fast start only a slow steady pan can still leak in, at the long time constant. */
	float maxOffsetChange = fastStart ? 10.f : 3.f;
	bool steady = true;
	for(int i = 0; i < 3; i++) {
		g_gyroMean[i] += (r[i] - g_gyroMean[i]) * meanK;
		if(fabsf(r[i] - g_gyroMean[i]) >= 1.f || fabsf(g_gyroMean[i] - g_gyroBias[i]) >= maxOffsetChange) {
			steady = false;
		}
	}
	g_gyroStill = steady ? g_gyroStill + seconds : 0.f;
	if(g_gyroStill < 0.3f) {
		return;
	}
	float k = seconds / (fastStart ? 0.3f : 4.f);
	if(k > 1.f) {
		k = 1.f;
	}
	for(int i = 0; i < 3; i++) {
		g_gyroBias[i] += (g_gyroMean[i] - g_gyroBias[i]) * k;
	}
	g_gyroBiasLearned += seconds;
	if(fastStart && g_gyroBiasLearned >= 1.f) {
		ctrDebugLog("arx: gyroscope bias %.2f %.2f %.2f dps", (double)g_gyroBias[0], (double)g_gyroBias[1],
		            (double)g_gyroBias[2]);
	}
}

bool ctrGyroRate(float * x, float * y, float * z) {
	*x = *y = *z = 0.f;
	/* The first samples after the switch on may still be settling */
	if(!g_gyroEnabled || osGetTime() - g_gyroEnabledTime < 100) {
		return false;
	}
	angularRate rate;
	hidGyroRead(&rate);
	if(rate.x == 0 && rate.y == 0 && rate.z == 0) {
		return false; /* hidScanInput found no fresh entry */
	}
	/* libctru names the three values of a shared memory entry x, z, y in memory order; Citra/Azahar write them as
	 * x, y, z of their axes, so the second one (libctru z) is the y of the axes above and the third (libctru y) z */
	float r[3] = { (float)rate.x / g_gyroRawPerDps, (float)rate.z / g_gyroRawPerDps, (float)rate.y / g_gyroRawPerDps };
	ctrGyroTrackBias(r);
	*x = r[0] - g_gyroBias[0];
	*y = r[1] - g_gyroBias[1];
	*z = r[2] - g_gyroBias[2];
	return true;
}

void ctrScanInput(void) {
	hidScanInput();
	g_held = hidKeysHeld();
	g_down = hidKeysDown();
	g_up = hidKeysUp();
	hidCircleRead(&g_circle);
	if(g_cstickReady) {
		irrstCstickRead(&g_cstick);
	}
	g_touching = (hidKeysHeld() & KEY_TOUCH) != 0;
	if(g_touching) {
		hidTouchRead(&g_touch);
	}
}

bool ctrTouchState(int * x, int * y) {
	if(g_touching) {
		*x = (int)g_touch.px;
		*y = (int)g_touch.py;
	}
	return g_touching;
}

/* 0: top screen of this frame (left eye in stereo; the 400x240 or the wide target, see ctrSetTopMode), 1: bottom screen */
static C3D_RenderTarget * g_targets[2] = { NULL, NULL };
/* Between the start of a frame (ctrEnsureFrame, ctrTryEnsureFrame) and ctrEndFrame: draws and clears outside a frame
 * would pile up in the command buffer */
static bool g_inFrame = false;
/* ctrBeginFrame has announced a frame that has not started yet: it starts with its first clear or draw
 * (ctrEnsureFrame), or earlier, at a write to a vertex buffer that finds the GPU done (ctrTryEnsureFrame) */
static bool g_framePending = false;
static void ctrEnsureFrame(void);
/* Frame profile: renderer time that is not the engine's (GPU waits, batch flushes) under a tag of its own */
static void ctrProfileChargeChild(const char * tag, u64 ticks);
/* Frames ended so far (ctrFrameCount): during a frame, the number of that frame */
static unsigned int g_frames = 0;

/*
 * Stereo 3D of the top screen (decisions/0010-stereo-3d.md). Lengths are Arx world units (about 1 cm),
 * measured along the view axis (w of the clip space).
 */
/* Half the distance between the two cameras at the full 3D slider (2.5x a real eye: the screen is small) */
#define CTR_STEREO_HALF_INTERAXIAL 8.f
/* Distance with no parallax (the screen plane): nearer geometry comes out of the screen, farther goes in */
#define CTR_STEREO_CONVERGENCE 300.f
/* The projection near plane (createProjectionMatrix in Camera.cpp). Exact stereo translation
 * needs culling margins down to this depth, rather than the former 100-unit parallax clamp. */
#define CTR_STEREO_NEAR_CLAMP 1.f

/* Right eye of the top screen; NULL if it could not be created (the game then stays mono) */
static C3D_RenderTarget * g_targetRight = NULL;
/* This frame is stereo: the 3D slider was above 0 at ctrBeginFrame */
static bool g_stereo = false;
/* 3D slider (0..1) and half the camera distance for this frame */
static float g_slider = 0.f;
static float g_eyeOffset = 0.f;
/* The 3D slider times the adaptive stereo factor (see ctrAdaptiveStereoUpdate) for this frame: the depth the eyes and
 * the top screen mode use. g_slider stays the raw position, which alone decides the wide mode. */
static float g_sliderEff = 0.f;

/*
 * Wide mode of the top screen (libctru's gfxSetWide): 800x240 pixels, each half as wide as usual, which doubles the
 * horizontal resolution. The engine and the renderer still see a 400x240 screen: only the target the top screen is
 * drawn on is twice as long (the clip space is the same, C3D_FrameDrawOn sets the GPU viewport to the target), and
 * the scissor is scaled (ctrClipScissor). Stereo 3D and the wide mode exclude each other: the 3D slider decides,
 * stereo first.
 */
typedef enum CtrTopMode { CTR_TOP_NONE = -1, CTR_TOP_MONO, CTR_TOP_STEREO, CTR_TOP_WIDE } CtrTopMode;
static const char * const g_topModeNames[] = { "mono", "stereo", "wide" };
/* The 400x240 target of the mono and stereo modes (left eye) and the 800x240 one of the wide mode (NULL if none) */
static C3D_RenderTarget * g_targetNarrow = NULL;
static C3D_RenderTarget * g_targetWide = NULL;
/* ctrSetWideEnabled */
static bool g_wideEnabled = false;
/* Mode of this frame, and the one last given to libctru and to the top screen output (none before the first frame) */
static CtrTopMode g_topMode = CTR_TOP_MONO;
static CtrTopMode g_topModeDisplay = CTR_TOP_NONE;
/* After a stereo frame the wide mode waits this long, so that the 3D slider on its way through 0 does not switch
 * modes back and forth; the first frame starts in it at once */
#define CTR_WIDE_DELAY_MS 500
static u64 g_lastStereoTime = 0; /* osGetTime of the last stereo frame */

bool ctrRenderInit(void) {
	unsigned int vramFreeBeforeWide;
	/* The 3DS framebuffers are stored rotated, so a 400x240 screen is a 240x400 target */
	g_targetNarrow = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
	g_targets[0] = g_targetNarrow;
	g_targets[1] = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
	if(!g_targets[0] || !g_targets[1]) {
		ctrDebugLog("arx: render target not created (top %s, bottom %s), VRAM free %u KiB", g_targets[0] ? "ok" : "failed",
		            g_targets[1] ? "ok" : "failed", (unsigned int)(vramSpaceFree() / 1024));
		return false;
	}
	/* Own colour and depth buffers (750 KiB of VRAM): the right eye is drawn after the whole left one */
	g_targetRight = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
	/* 1500 KiB of VRAM, kept for the whole run: switching modes allocates nothing. The framebuffers of the top
	 * screen always have room for 800x240 (gfxSetScreenFormat), so the transfer of this target fits them.
	 * The VRAM is measured once the other targets exist: libctru's allocator reports 0 before its first allocation. */
	vramFreeBeforeWide = (unsigned int)(vramSpaceFree() / 1024);
	if(g_wideSupported && g_wideEnabled) {
		g_targetWide = C3D_RenderTargetCreate(240, 800, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
	}
	ctrDebugLog("arx: render targets: VRAM free %u KiB before the wide target, %u KiB after, wide target %s", vramFreeBeforeWide,
	            (unsigned int)(vramSpaceFree() / 1024),
	            g_targetWide ? "ok"
	                         : !g_wideSupported ? "not created (Old 2DS)"
	                         : !g_wideEnabled ? "not created, wide top screen off (config)" : "failed, wide top screen off");
	if(!ctrGpuInit()) {
		return false;
	}
	C3D_RenderTargetSetOutput(g_targets[0], GFX_TOP, GFX_LEFT, CTR_DISPLAY_TRANSFER_FLAGS);
	C3D_RenderTargetSetOutput(g_targets[1], GFX_BOTTOM, GFX_LEFT, CTR_DISPLAY_TRANSFER_FLAGS);
	if(g_targetRight) {
		C3D_RenderTargetSetOutput(g_targetRight, GFX_TOP, GFX_RIGHT, CTR_DISPLAY_TRANSFER_FLAGS);
	} else {
		ctrDebugLog("arx: no right eye render target (VRAM free %u KiB), stereo 3D off", (unsigned int)(vramSpaceFree() / 1024));
	}
	return true;
}

/*
 * Screen clears, asked for during the frame and issued at its end (ctrIssueClears), at most one GX fill per target:
 * the clear to black at the start of the frame (ctrStartFrame) and the engine's own (ctrClearScreen) used to cost a
 * fill each. Targets by index: the top screen of this frame (g_targets[0], the screen number), the bottom screen
 * (g_targets[1]) and the right eye (g_targetRight).
 */
enum { CTR_CLEAR_TOP = 0, CTR_CLEAR_BOTTOM = 1, CTR_CLEAR_RIGHT = 2, CTR_CLEAR_TARGETS = 3 };
static unsigned int g_clearColor[CTR_CLEAR_TARGETS]; /* the last colour asked for (0xRRGGBBAA) */
static bool g_clearPending[CTR_CLEAR_TARGETS];
/* The frame has drawn on the target (C3D_FrameDrawOn, see ctrNoteTargetDrawn) */
static bool g_targetDrawn[CTR_CLEAR_TARGETS];
/* Fills the frame would have cost with a fill per clear asked for */
static unsigned int g_clearsRequested = 0;
static bool g_unknownTargetLogged = false;
#if ARX_CPU_SELFCHECK
/* A clear asked for after the frame's clears were issued (the last colour asked for wins by construction: one
 * colour per target, overwritten by every request) */
static bool g_clearsIssued = false;
static bool g_selfClearLate = false;
static bool g_selfClearLogged = false;
#endif

static C3D_RenderTarget * ctrClearTarget(int i) {
	return i == CTR_CLEAR_RIGHT ? g_targetRight : g_targets[i];
}

static void ctrRequestClear(int i, unsigned int color) {
	g_clearColor[i] = color;
	g_clearPending[i] = true;
	g_clearsRequested++;
	#if ARX_CPU_SELFCHECK
	if(g_clearsIssued) {
		g_selfClearLate = true;
	}
	#endif
}

/* At each C3D_FrameDrawOn of the frame (the first draw on a target in it, see g_drawTarget) */
static void ctrNoteTargetDrawn(const C3D_RenderTarget * target) {
	int i;
	for(i = 0; i < CTR_CLEAR_TARGETS; i++) {
		if(target == ctrClearTarget(i)) {
			g_targetDrawn[i] = true;
			return;
		}
	}
	/* Not a target of this frame: rather a fill too many than a clear lost */
	if(!g_unknownTargetLogged) {
		g_unknownTargetLogged = true;
		ctrDebugLog("arx: draw on an unknown render target, every clear of the frame issued");
	}
	for(i = 0; i < CTR_CLEAR_TARGETS; i++) {
		g_targetDrawn[i] = true;
	}
}

void ctrClearScreen(int screen, unsigned int color) {
	ctrEnsureFrame();
	if(g_inFrame && screen >= 0 && screen < 2 && g_targets[screen]) {
		ctrRequestClear(screen, color);
		if(screen == 0 && g_stereo) {
			/* The right eye replays the left eye's draws, so it starts from the same colour */
			ctrRequestClear(CTR_CLEAR_RIGHT, color);
		}
	}
}

/*
 * The frame's clears, after its last draw (right eye included) and before C3D_FrameEnd. The picture is the one a fill
 * per clear gave: every fill of a frame, whenever asked for, is queued before C3D_FrameEnd queues the command list,
 * and the GX queue runs in order, so all of them ran before the frame's first draw and only the last one of each
 * target counted; the depth is 0 in all of them. A target the frame did not draw on gets no fill: citro3d transfers
 * only the targets drawn on (C3D_FrameDrawOn sets target->used) to the screens, and every frame asks for a clear to
 * black of its targets at its start, so the next frame that draws on this one clears it before its draws.
 */
static void ctrIssueClears(void) {
	unsigned int filled = 0, unused = 0;
	int i;
	#if ARX_CPU_SELFCHECK
	unsigned int mismatches = g_selfClearLate ? 1u : 0u;
	#endif
	for(i = 0; i < CTR_CLEAR_TARGETS; i++) {
		C3D_RenderTarget * target = ctrClearTarget(i);
		#if ARX_CPU_SELFCHECK
		/* A target citro3d transfers to a screen that the frame did not mark drawn: it would go out without its fill */
		if(target && target->used && !g_targetDrawn[i]) {
			mismatches++;
		}
		#endif
		if(!g_clearPending[i]) {
			continue;
		}
		g_clearPending[i] = false;
		if(target && g_targetDrawn[i]) {
			C3D_RenderTargetClear(target, C3D_CLEAR_ALL, g_clearColor[i], 0);
			filled++;
		} else {
			unused++;
		}
	}
	ctrProfileCount("target clears requested", g_clearsRequested);
	ctrProfileCount("target clears filled", filled);
	ctrProfileCount("target clears unused", unused);
	g_clearsRequested = 0;
	#if ARX_CPU_SELFCHECK
	g_clearsIssued = true;
	ctrProfileCount("selfcheck clear mismatches", mismatches);
	if(mismatches > 0 && !g_selfClearLogged) {
		g_selfClearLogged = true;
		ctrDebugLog("arx: clear selfcheck: MISMATCH in frame %u (late clear %d, drawn %d%d%d, used %d%d%d)",
		            g_frames + 1, g_selfClearLate ? 1 : 0, g_targetDrawn[0] ? 1 : 0, g_targetDrawn[1] ? 1 : 0,
		            g_targetDrawn[2] ? 1 : 0, g_targets[0] && g_targets[0]->used ? 1 : 0,
		            g_targets[1] && g_targets[1]->used ? 1 : 0, g_targetRight && g_targetRight->used ? 1 : 0);
	}
	#endif
}

/* ---- Drawing: shaders, textures, batches ---- */

/* Per-frame pool: the indices of this frame's indexed draws, the vertices the engine keeps in its own memory
 * (ctrGpuPoolAlloc) and the depth clear quads. The GPU reads it after ctrEndFrame and the right eye replays from it,
 * so it is only reset when the next frame starts, after the wait for the GPU. The engine's vertex buffers are read in
 * place (ctrLinearAlloc). */
#define CTR_VERTEX_POOL_BYTES (1536 * 1024)

static shaderProgram_s g_program;      /* textured.v.pica: the vertices the engine projects itself (CTR_VTX_TL28) */
static shaderProgram_s g_worldProgram; /* world.v.pica: CTR_VTX_WORLD24 and CTR_VTX_WORLD40 */
static int g_worldMvpLoc = -1;
static int g_worldStereoLoc = -1;
static int g_mapLoc = -1;
static int g_depthLoc = -1;
static int g_stereoLoc = -1;
/* Vertex loaders of the two programs: position (3 floats for the world, x, y, z, w for TL), colour (4 bytes), texture
 * coordinates (2 floats). The stride and the padding are the vertex buffer's (ctrApplyBatchState). */
static C3D_AttrInfo g_attrWorld;
static C3D_AttrInfo g_attrTL;
static bool g_gpuReady = false;
static void * g_vertexPool = NULL;
static size_t g_vertexPoolUsed = 0;
static bool g_vertexPoolOverflowLogged = false;
/* Linear memory and textures, for the "memory" line after each frame summary line (ctrMemorySummary) and the texture
 * memory lines (ctrTexMemoryLog). "Interval": since the last summary line. */
static size_t g_vbLinearBytes = 0;          /* blocks the vertex buffers hold (ctrLinearAlloc), spare blocks included */
static size_t g_vbLinearMost = 0;           /* the most of it in the interval */
static size_t g_deferredBytes = 0;          /* linear memory and texels waiting for the GPU before being freed */
static size_t g_texLinearBytes = 0;         /* texels of the live textures in linear memory */
static size_t g_texVramBytes = 0;           /* and in VRAM */
static unsigned int g_texCount = 0;
/* Texels and number of the live textures by CtrTexFormat, linear memory and VRAM together */
#define CTR_TEX_FORMAT_COUNT 7
_Static_assert(CTR_TEX_A8 + 1 == CTR_TEX_FORMAT_COUNT, "CTR_TEX_FORMAT_COUNT counts the CtrTexFormat values");
static size_t g_texFormatBytes[CTR_TEX_FORMAT_COUNT];
static unsigned int g_texFormatCount[CTR_TEX_FORMAT_COUNT];
static u32 g_linearLowest = 0xFFFFFFFFu;    /* lowest linearSpaceFree seen in the interval (ctrLinearSample) */
static unsigned int g_vbReserveRefusals = 0; /* vertex buffer blocks refused for the reserve in the interval */
static unsigned int g_texCreateFailures = 0; /* textures not created in the interval */
static unsigned int g_texVramPlaced = 0;     /* textures created in VRAM in the interval */
static unsigned int g_linearReclaims = 0;    /* ctrLinearReclaim runs in the interval */
static unsigned int g_texDropped = 0;        /* VRAM textures not staged (heap short) in the interval */
static size_t g_vertexPoolPeak = 0;          /* the most of the frame's pool a frame used in the interval */
/* Pool allocations refused (pool full) in the interval: each one a draw dropped (its indices or vertices); the VRAM
 * uploads check for room before they take theirs (ctrTexCopyStaged) and are never refused */
static unsigned int g_vertexPoolDropped = 0;
static u64 g_texLogTime = 0;                 /* osGetTime of the last texture memory line, 0 if none */
static unsigned int g_texLogSkipped = 0;     /* texture memory lines left out since that one */
static u64 g_drawRejectLogTime = 0;          /* osGetTime of the last line about a draw rejected (ctrEnqueue) */
static unsigned int g_drawRejectSkipped = 0;
/* Frame summary counters: draw calls and triangles of the current frame, uploads since the last summary line */
static unsigned int g_drawCalls = 0;
static unsigned int g_drawnTriangles = 0;
/* What the current frame's batches set (ctrDrawBatch, ctrApplyBatchState), right eye included: counts at frame end */
typedef struct CtrFlushCounts {
	unsigned int bufFull;   /* full BufInfo setups */
	unsigned int bufBase;   /* vertex bases written in place */
	unsigned int targets;   /* C3D_FrameDrawOn */
	unsigned int texBinds;
	unsigned int texUnbinds;
	unsigned int programs;  /* C3D_BindProgram */
	unsigned int opaque;    /* batches with blend One/Zero (off) and no alpha test */
	unsigned int alphaTest; /* blend One/Zero, alpha test */
	unsigned int blended;   /* any other blend, alpha test or not */
} CtrFlushCounts;
static CtrFlushCounts g_flushCounts;
static unsigned int g_texUploads = 0;
static unsigned int g_texUploadTexels = 0;
/* CPU time of the renderer since the last summary line, in system ticks: the waits at the start of a frame
 * (ctrStartFrame) and the longest of them, the engine's submits (ctrSubmitEnd) and the part of them already
 * counted as one of those waits or as a flush, the batch flushes (ctrFlushBatch) and the right eye's replay */
static u64 g_gpuWaitTicks = 0;
static u64 g_gpuWaitTicksMax = 0;
static u64 g_submitTicks = 0;
static u64 g_submitNestedTicks = 0;
static u64 g_flushTicks = 0;
static u64 g_rightEyeTicks = 0;
/* Frames since the last summary line that waited at their end for the previous frame's swap (ctrWaitForSwap) */
static unsigned int g_swapWaitFrames = 0;
/*
 * citro3d's frame timers since the last summary line, in microseconds. "gpu draw" (C3D_GetDrawingTime): from the start
 * of the frame's GX queue in C3D_FrameEnd (the clears' memory fills, the command list, the display transfers) to the
 * queue's completion callback; final once the next C3D_FrameBegin has waited for that queue (ctrStartFrame).
 * "c3d cpu" (C3D_GetProcessingTime, no GPU time at all): CPU wall time from the end of C3D_FrameBegin's wait to
 * C3D_FrameEnd's submission, i.e. the whole frame build between them: the VBlank sync (C3D_FrameSync), the engine's
 * render work and batch flushes, the right eye replay and the late swap wait, and after an early start
 * (ctrTryEnsureFrame) the rest of the engine's update too; final after C3D_FrameEnd (ctrEndFrame).
 */
typedef struct CtrGpuTime {
	u64 usSum;
	unsigned int usMax;
	unsigned int samples;
} CtrGpuTime;
static CtrGpuTime g_gpuDraw;
static CtrGpuTime g_c3dCpu;
/* A frame was submitted whose drawing time has not been read yet */
static bool g_gpuDrawPending = false;

static void ctrNoteGpuTime(CtrGpuTime * t, float ms) {
	/* Integers from here on: the summary line formats no float (see ctrDebugLog); an hour at most fits the cast */
	const unsigned int us = ms <= 0.f ? 0u : ms >= 3600000.f ? 3600000000u : (unsigned int)(ms * 1000.f + .5f);
	t->usSum += us;
	if(us > t->usMax) {
		t->usMax = us;
	}
	t->samples++;
}

/* Draws waiting for the GPU: one ctrGpuDraw, or several in a row with the same source, primitive list, texture, state
 * and uniforms and adjacent vertex ranges (arrays) or indices (one after the other in the pool) */
typedef struct CtrBatch {
	int screen;
	void * tex;
	CtrDrawState state;
	int format;                     /* CtrVertexFormat */
	int primitive;                  /* CtrPrimitive */
	const void * vertices;          /* vertex 0 of the buffer (arrays) or of the indices */
	int first;                      /* arrays: first vertex */
	int count;                      /* vertices (arrays) or indices; 0: no batch */
	const unsigned short * indices; /* in the pool; NULL for arrays */
	float uniforms[16];             /* see CtrDraw */
} CtrBatch;
/* No batch (screen -1, count 0); the state fields in CtrDrawState order: blending ONE, ZERO, the rest 0 */
static CtrBatch g_batch = { -1, NULL, { 0, 0, CTR_BLEND_ONE, CTR_BLEND_ZERO, 0, 0.f, 0, 0, 0, 0, 0, 0, 0.f, 0.f, 0, CTR_WRAP_REPEAT, 2, 1, 0 }, 0, 0, NULL, 0, 0,
                            NULL,
                            { 0.f } };
static CtrDrawState g_drawState = { 0, 0, CTR_BLEND_ONE, CTR_BLEND_ZERO, 0, 0.f, 0, 0, 0, 0, 0, 0, 0.f, 0.f, 0,
                                     CTR_WRAP_REPEAT, 2, 1, 0 };

/* Top screen batches of this stereo frame, replayed for the right eye in ctrEndFrame. Their vertices and indices stay
 * where they are (vertex buffers, pool) until the next frame starts, so only the batch descriptions are kept. */
typedef struct CtrTopBatch {
	CtrBatch batch;
	C3D_Tex tex; /* copy of the batch texture's description (valid when batch.tex is not NULL) */
} CtrTopBatch;
#define CTR_MAX_TOP_BATCHES 8192
static CtrTopBatch * g_topBatches = NULL;
static int g_topBatchCount = 0;
static int g_topBatchCapacity = 0;
static bool g_topBatchesFullLogged = false;
static bool g_rightEyeCutLogged = false;
/* Right eye records found overwritten (ctrDrawRightEye), logged at most 4 times per run */
static unsigned int g_badRecordsLogged = 0;
/* Command buffer words one replayed batch may need (state, shader switch, uniforms, buffers, draw) */
#define CTR_REPLAY_CMD_WORDS 1024

/* Target drawn on last in this frame: C3D_FrameDrawOn marks the framebuffer dirty, which flushes it on the next draw */
static C3D_RenderTarget * g_drawTarget = NULL;

/*
 * What citro3d's context holds of the batches drawn so far: ctrApplyBatchState sets only what changes from one batch
 * to the next (each setter makes citro3d write its registers again at the next draw). Forgotten when a frame starts,
 * so every frame sets everything once.
 */
typedef struct CtrApplied {
	int program;          /* 1 world, 0 textured (also the vertex loaders), -1 unknown */
	const void * bufBase; /* the vertex buffer of the BufInfo, with its format */
	int bufFormat;
	/* citro3d's BufInfo (its context's) after a full setup of bufFormat that BufInfo_Add accepted; NULL: the next
	 * vertex source is set up in full. C3D_FrameDrawOn does not touch it: it holds across target switches. */
	C3D_BufInfo * bufInfo;
	bool uniformsValid;   /* false: the registers of the program's uniforms may hold anything */
	float uniforms[16];
	float stereo[3];
	int depth;            /* enable | function << 4 | write mask << 8; -1 unknown */
	int alphaTest;
	int blend;            /* source | destination << 8 */
	int cull;
	int scissor[5];       /* mode, left, top, right, bottom */
	int texEnv;           /* 1: texture times colour, 0: colour only */
	const void * tex;     /* texture bound to unit 0 (handle and texel address), NULL unknown */
	const void * texData;
	int texWrap; /* CtrTexWrap the bound texture's parameters were set to, -1 = unknown */
	int texUnit;          /* 1: a texture bound to unit 0 (maybe one tex no longer names), 0: none, -1 unknown */
} CtrApplied;
static CtrApplied g_applied;

static void ctrForgetApplied(void) {
	g_applied.program = -1;
	g_applied.bufBase = NULL;
	g_applied.bufFormat = -1;
	g_applied.bufInfo = NULL;
	g_applied.uniformsValid = false;
	g_applied.depth = -1;
	g_applied.alphaTest = -1;
	g_applied.blend = -1;
	g_applied.cull = -1;
	g_applied.scissor[0] = -1;
	g_applied.texEnv = -1;
	g_applied.tex = NULL;
	g_applied.texData = NULL;
	g_applied.texWrap = -1;
	g_applied.texUnit = -1;
}

static GPU_BLENDFACTOR ctrBlendFactor(int f) {
	switch(f) {
		case CTR_BLEND_ZERO: return GPU_ZERO;
		case CTR_BLEND_ONE: return GPU_ONE;
		case CTR_BLEND_SRC_COLOR: return GPU_SRC_COLOR;
		case CTR_BLEND_ONE_MINUS_SRC_COLOR: return GPU_ONE_MINUS_SRC_COLOR;
		case CTR_BLEND_SRC_ALPHA: return GPU_SRC_ALPHA;
		case CTR_BLEND_ONE_MINUS_SRC_ALPHA: return GPU_ONE_MINUS_SRC_ALPHA;
		case CTR_BLEND_DST_COLOR: return GPU_DST_COLOR;
		case CTR_BLEND_ONE_MINUS_DST_COLOR: return GPU_ONE_MINUS_DST_COLOR;
		case CTR_BLEND_DST_ALPHA: return GPU_DST_ALPHA;
		case CTR_BLEND_ONE_MINUS_DST_ALPHA: return GPU_ONE_MINUS_DST_ALPHA;
		case CTR_BLEND_SRC_ALPHA_SATURATE: return GPU_SRC_ALPHA_SATURATE;
		default: return GPU_ONE;
	}
}

/* One half (C3D_RGB or C3D_Alpha) of the stage 0 combiner for a textured draw, from a TextureStage::TextureOp */
static void ctrTexEnvOp(C3D_TexEnv * env, C3D_TexEnvMode mode, int op) {
	switch(op) {
		case 0: /* disable: the vertex colour */
			C3D_TexEnvSrc(env, mode, GPU_PRIMARY_COLOR, 0, 0);
			C3D_TexEnvFunc(env, mode, GPU_REPLACE);
			break;
		case 1: /* select the first argument: the texture */
			C3D_TexEnvSrc(env, mode, GPU_TEXTURE0, 0, 0);
			C3D_TexEnvFunc(env, mode, GPU_REPLACE);
			break;
		default: /* modulate, 2x, 4x */
			C3D_TexEnvSrc(env, mode, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
			C3D_TexEnvFunc(env, mode, GPU_MODULATE);
			if(op == 3) {
				C3D_TexEnvScale(env, mode, GPU_TEVSCALE_2);
			} else if(op == 4) {
				C3D_TexEnvScale(env, mode, GPU_TEVSCALE_4);
			}
			break;
	}
}

static bool ctrSameState(const CtrDrawState * a, const CtrDrawState * b) {
	return a->depthTest == b->depthTest && a->depthWrite == b->depthWrite && a->blendSrc == b->blendSrc && a->blendDst == b->blendDst
	       && a->alphaTest == b->alphaTest && a->stereoScale == b->stereoScale && a->depthClear == b->depthClear
	       && a->clipLeft == b->clipLeft && a->clipTop == b->clipTop && a->clipRight == b->clipRight && a->clipBottom == b->clipBottom
	       && a->fog == b->fog && a->fogStart == b->fogStart && a->fogEnd == b->fogEnd && a->fogColor == b->fogColor
	       && a->wrap == b->wrap && a->colorOp == b->colorOp && a->alphaOp == b->alphaOp && a->darkness == b->darkness;
}

void ctrGpuSetDrawState(const CtrDrawState * state) {
	if(state) {
		g_drawState = *state;
	}
}

typedef struct CtrGpuTexture {
	C3D_Tex tex;
	enum CtrTexFormat format;
	size_t bytes; /* memory of every mip level (tex.size is that of the first) */
	/* 1 + the number of the last frame that drew with it (g_frames), or whose GPU work writes it (a VRAM upload), 0 if
	 * none: the frame tag, see ctrTexDestroy */
	unsigned int drawnFrame;
	/* Texels in VRAM (linear memory was short, ctrTexCreate): the GPU copies them there out of `staged`, through the
	 * frame's pool, before the draws of a frame (ctrTexCopyStaged) */
	bool vram;
	bool waiting;                      /* VRAM: some texels no upload has reached yet, its draws are dropped (ctrEnqueue) */
	size_t unwritten;                  /* VRAM, while waiting: bytes at the end of the texture no copy has reached */
	unsigned char * staged;            /* VRAM: tiled texels (heap) not yet copied, NULL if none */
	/* Copies of `staged` go round the texture from stagedStart (0, or where the copy of an earlier upload stopped) */
	size_t stagedStart;
	size_t stagedDone;                 /* bytes of `staged` already copied, from stagedStart on */
	struct CtrGpuTexture * nextUpload; /* next texture in g_texUploadQueue */
} CtrGpuTexture;

/* One vertex shader program from an embedded shbin */
static bool ctrLoadProgram(shaderProgram_s * program, const unsigned char * shbin, unsigned int size, const char * name) {
	DVLB_s * dvlb = DVLB_ParseFile((u32 *)shbin, size);
	if(dvlb) {
		shaderProgramInit(program);
		if(shaderProgramSetVsh(program, &dvlb->DVLE[0]) == 0) {
			return true;
		}
		/* Not shaderProgramFree: after a failed shaderInstanceInit the instance may hold garbage pointers */
		DVLB_Free(dvlb);
	}
	ctrDebugLog("arx: %s shader not loaded", name);
	return false;
}

bool ctrGpuInit(void) {
	if(g_gpuReady) {
		return true;
	}
	if(!ctrLoadProgram(&g_program, ctr_textured_shbin, ctr_textured_shbin_size, "textured")
	   || !ctrLoadProgram(&g_worldProgram, ctr_world_shbin, ctr_world_shbin_size, "world")) {
		return false;
	}
	g_worldMvpLoc = shaderInstanceGetUniformLocation(g_worldProgram.vertexShader, "mvp");
	g_worldStereoLoc = shaderInstanceGetUniformLocation(g_worldProgram.vertexShader, "stereo");
	g_mapLoc = shaderInstanceGetUniformLocation(g_program.vertexShader, "map");
	g_depthLoc = shaderInstanceGetUniformLocation(g_program.vertexShader, "depth");
	g_stereoLoc = shaderInstanceGetUniformLocation(g_program.vertexShader, "stereo");
	if(g_worldMvpLoc < 0 || g_worldStereoLoc < 0 || g_mapLoc < 0 || g_depthLoc < 0 || g_stereoLoc < 0) {
		/* C3D_FVUnifSet does not check the register */
		ctrDebugLog("arx: shader uniforms missing (mvp %d, stereo %d, map %d, depth %d, stereo %d)", g_worldMvpLoc,
		            g_worldStereoLoc, g_mapLoc, g_depthLoc, g_stereoLoc);
		return false;
	}
	AttrInfo_Init(&g_attrWorld);
	AttrInfo_AddLoader(&g_attrWorld, 0, GPU_FLOAT, 3);         /* position */
	AttrInfo_AddLoader(&g_attrWorld, 1, GPU_UNSIGNED_BYTE, 4); /* colour, 0..255 */
	AttrInfo_AddLoader(&g_attrWorld, 2, GPU_FLOAT, 2);         /* texture coordinates */
	AttrInfo_Init(&g_attrTL);
	AttrInfo_AddLoader(&g_attrTL, 0, GPU_FLOAT, 4);            /* x, y, z, w */
	AttrInfo_AddLoader(&g_attrTL, 1, GPU_UNSIGNED_BYTE, 4);
	AttrInfo_AddLoader(&g_attrTL, 2, GPU_FLOAT, 2);
	ctrForgetApplied();
	g_vertexPool = linearAlloc(CTR_VERTEX_POOL_BYTES);
	if(!g_vertexPool) {
		ctrDebugLog("arx: vertex pool (%u KiB) not allocated, linear free %u KiB", (unsigned int)(CTR_VERTEX_POOL_BYTES / 1024),
		            (unsigned int)(linearSpaceFree() / 1024));
		return false;
	}
	g_gpuReady = true;
	return true;
}

static GPU_TEXCOLOR ctrTexColor(enum CtrTexFormat format) {
	switch(format) {
		case CTR_TEX_RGBA4: return GPU_RGBA4;
		case CTR_TEX_RGBA5551: return GPU_RGBA5551;
		case CTR_TEX_LA8: return GPU_LA8;
		case CTR_TEX_LA4: return GPU_LA4;
		case CTR_TEX_L8: return GPU_L8;
		case CTR_TEX_A8: return GPU_A8;
		case CTR_TEX_RGB565: break;
	}
	return GPU_RGB565;
}

static const char * ctrTexFormatName(enum CtrTexFormat format) {
	switch(format) {
		case CTR_TEX_RGBA4: return "RGBA4";
		case CTR_TEX_RGBA5551: return "RGBA5551";
		case CTR_TEX_LA8: return "LA8";
		case CTR_TEX_LA4: return "LA4";
		case CTR_TEX_L8: return "L8";
		case CTR_TEX_A8: return "A8";
		case CTR_TEX_RGB565: break;
	}
	return "RGB565";
}

/* One byte per texel or two */
static bool ctrTexFormatIs8Bit(enum CtrTexFormat format) {
	return format == CTR_TEX_LA4 || format == CTR_TEX_L8 || format == CTR_TEX_A8;
}

/* The live textures by format for the memory lines: "RGB565 <KiB> (<count>), RGBA4 ..." */
static void ctrTexFormatSummary(char * out, size_t size) {
	size_t used = 0;
	int format;
	out[0] = '\0';
	for(format = 0; format < CTR_TEX_FORMAT_COUNT && used < size; format++) {
		const int written = snprintf(out + used, size - used, "%s%s %u (%u)", format ? ", " : "",
		                             ctrTexFormatName((enum CtrTexFormat)format),
		                             (unsigned int)(g_texFormatBytes[format] / 1024), g_texFormatCount[format]);
		if(written < 0) {
			break;
		}
		used += (size_t)written;
	}
}

/* Free linear memory now, for the lowest of the interval: after each allocation (vertex buffers, textures) and at each
 * frame start, before the deferred frees */
static void ctrLinearSample(void) {
	const u32 freeBytes = linearSpaceFree();
	if(freeBytes < g_linearLowest) {
		g_linearLowest = freeBytes;
	}
}

/* The largest block linearAlloc gives now, to 4 KiB: libctru has no call for it, so trial allocations (freed at once)
 * in a binary search. For the texture memory lines only: linearSpaceFree counts every hole. */
static unsigned int ctrLinearLargestKiB(void) {
	u32 low = 0, high = linearSpaceFree() / 4096u;
	while(low < high) {
		const u32 mid = low + (high - low + 1u) / 2u;
		void * probe = linearAlloc(mid * 4096u);
		if(probe) {
			linearFree(probe);
			low = mid;
		} else {
			high = mid - 1u;
		}
	}
	return (unsigned int)low * 4u;
}

/* Texture memory lines in sdmc:/arx-debug.txt at most this often (the ones left out are counted in the next) */
#define CTR_TEX_LOG_INTERVAL_MS 2000

/* A texture that did not get memory (or got it in VRAM): what there was, in a line at most every 2 s */
static void ctrTexMemoryLog(const char * what, int width, int height, enum CtrTexFormat format) {
	const u64 now = osGetTime();
	unsigned int heapUsed, linearFree;
	if(g_texLogTime != 0 && now - g_texLogTime < CTR_TEX_LOG_INTERVAL_MS) {
		g_texLogSkipped++;
		return;
	}
	g_texLogTime = now;
	ctrMemoryKiB(&heapUsed, &linearFree);
	ctrDebugLog("arx: texture %dx%d %s (%u KiB) %s: linear free %u KiB (largest block %u KiB), vram free %u KiB, heap used "
	            "%u KiB, vb linear %u KiB, waiting for the gpu %u KiB, textures %u (linear %u KiB, vram %u KiB), frame %u, "
	            "%u such lines left out before",
	            width, height, ctrTexFormatName(format),
	            (unsigned int)((unsigned int)width * (unsigned int)height * (ctrTexFormatIs8Bit(format) ? 1u : 2u) / 1024u),
	            what, linearFree, ctrLinearLargestKiB(), (unsigned int)(vramSpaceFree() / 1024), heapUsed,
	            (unsigned int)(g_vbLinearBytes / 1024), (unsigned int)(g_deferredBytes / 1024), g_texCount,
	            (unsigned int)(g_texLinearBytes / 1024), (unsigned int)(g_texVramBytes / 1024), g_frames, g_texLogSkipped);
	g_texLogSkipped = 0;
}

static bool ctrLinearReclaim(void);

/* A side C3D_TexInit accepts (citro3d's C3D_TexInitWithParams): a power of two from 8 to 1024 */
static bool ctrTexSideSupported(int side) {
	return side >= 8 && side <= 1024 && (side & (side - 1)) == 0;
}

void * ctrTexCreate(int width, int height, enum CtrTexFormat format, int levels) {
	const GPU_TEXCOLOR color = ctrTexColor(format);
	/* Mip levels after the first, each half the size, down to 8x8 at least (the smallest tile) */
	int maxLevel = 0;
	while(maxLevel + 1 < levels && (width >> (maxLevel + 1)) >= 8 && (height >> (maxLevel + 1)) >= 8) {
		maxLevel++;
	}
	CtrGpuTexture * t;
	bool created = false;
	if(!ctrTexSideSupported(width) || !ctrTexSideSupported(height)) {
		/* No memory would help: nothing reclaimed, a reason of its own in the trace */
		g_texCreateFailures++;
		ctrTexMemoryLog("not created (size not supported: sides are powers of two from 8 to 1024)", width, height,
		                format);
		return NULL;
	}
	t = (CtrGpuTexture *)malloc(sizeof(CtrGpuTexture));
	if(t) {
		/* 16-bit or 8-bit texels: half or a quarter of the linear memory of RGBA8. Linear memory first; when it is
		 * short, what the vertex buffers can do without, then VRAM (written by the GPU, see ctrTexUpload). */
		const C3D_TexInitParams linearParams = { (u16)width, (u16)height, (u8)maxLevel, color, GPU_TEX_2D, false };
		const C3D_TexInitParams vramParams = { (u16)width, (u16)height, (u8)maxLevel, color, GPU_TEX_2D, true };
		t->vram = false;
		created = C3D_TexInitWithParams(&t->tex, NULL, linearParams);
		if(!created && ctrLinearReclaim()) {
			created = C3D_TexInitWithParams(&t->tex, NULL, linearParams);
		}
		if(!created) {
			created = C3D_TexInitWithParams(&t->tex, NULL, vramParams);
			t->vram = created;
		}
	}
	ctrLinearSample();
	if(!created) {
		/* The renderer then draws with the vertex colour only (white quads, decisions/0005-bringup-bugs.md) */
		g_texCreateFailures++;
		ctrTexMemoryLog("not created", width, height, format);
		free(t);
		return NULL;
	}
	t->format = format;
	t->bytes = C3D_TexCalcTotalSize(t->tex.size, t->tex.maxLevel);
	t->drawnFrame = 0;
	t->waiting = t->vram;
	t->unwritten = t->vram ? t->bytes : 0;
	t->staged = NULL;
	t->stagedStart = 0;
	t->stagedDone = 0;
	t->nextUpload = NULL;
	g_texCount++;
	g_texFormatBytes[format] += t->bytes;
	g_texFormatCount[format]++;
	if(t->vram) {
		g_texVramBytes += t->bytes;
		g_texVramPlaced++;
		ctrTexMemoryLog("placed in VRAM", width, height, format);
	} else {
		g_texLinearBytes += t->bytes;
	}
	/* The UI canvas is drawn at half size on the bottom screen: linear filtering, like the GL renderer */
	C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR);
	if(t->tex.maxLevel > 0) {
		/* Trilinear, as the GL renderer's GL_LINEAR_MIPMAP_LINEAR for its mipmapped textures (GLTexture::apply) */
		C3D_TexSetFilterMipmap(&t->tex, GPU_LINEAR);
	}
	C3D_TexSetWrap(&t->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	return t;
}

/* The PICA200 stores 8x8 tiles in row-major order; texels inside a tile are in Morton order. */
static unsigned int ctrMortonInTile(unsigned int x, unsigned int y) {
	return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

void * ctrTexCreateOrReuse(void * existing, int width, int height, enum CtrTexFormat format, int levels) {
	CtrGpuTexture * t = (CtrGpuTexture *)existing;
	if(t && t->tex.width == width && t->tex.height == height && t->format == format
	   && (t->tex.maxLevel > 0) == (levels > 1)) {
		return t;
	}
	ctrTexDestroy(existing);
	return ctrTexCreate(width, height, format, levels);
}

/*
 * The next mip level of RGBA8 pixels: each texel the mean of 2x2. With alpha the colours are weighted by it (the
 * transparent black of colour keys and of the padding does not darken the edges); binaryAlpha keeps alpha 0 or 255
 * (RGBA5551, cut out with the alpha test).
 */
static void ctrTexHalveRgba(unsigned char * dst, const unsigned char * src, int width, int height, bool weighted,
                            bool binaryAlpha) {
	const int w = width / 2;
	const int h = height / 2;
	int x, y, c;
	for(y = 0; y < h; y++) {
		const unsigned char * row0 = src + (size_t)(2 * y) * (size_t)width * 4;
		const unsigned char * row1 = row0 + (size_t)width * 4;
		unsigned char * out = dst + (size_t)y * (size_t)w * 4;
		for(x = 0; x < w; x++, out += 4) {
			const unsigned char * p0 = row0 + x * 8;
			const unsigned char * p1 = p0 + 4;
			const unsigned char * p2 = row1 + x * 8;
			const unsigned char * p3 = p2 + 4;
			const unsigned int a = (unsigned int)p0[3] + p1[3] + p2[3] + p3[3];
			if(weighted && a > 0) {
				for(c = 0; c < 3; c++) {
					const unsigned int sum = (unsigned int)p0[c] * p0[3] + (unsigned int)p1[c] * p1[3]
					                         + (unsigned int)p2[c] * p2[3] + (unsigned int)p3[c] * p3[3];
					out[c] = (unsigned char)((sum + a / 2) / a);
				}
			} else {
				for(c = 0; c < 3; c++) {
					out[c] = (unsigned char)(((unsigned int)p0[c] + p1[c] + p2[c] + p3[c] + 2) / 4);
				}
			}
			out[3] = binaryAlpha ? (unsigned char)(a >= 2 * 255 ? 255 : 0) : (unsigned char)((a + 2) / 4);
		}
	}
}

/* An 8-bit component to 0..max (4, 5 or 6 bits), rounded to the nearest level: the GPU expands it back by
 * replicating its high bits, which maps the levels evenly onto 0..255. RGBA4 alpha keeps its alpha test cutoff
 * (128 and up pass). Looked up in tables built once at start: one byte load per component of every texel, instead
 * of a multiply and a division by 255 (which the compiler turns into a multiply-high and shifts). */
static u8 g_quantize4[256]; /* 0..15 */
static u8 g_quantize5[256]; /* 0..31 */
static u8 g_quantize6[256]; /* 0..63 */

static void ctrQuantizeInit(void) __attribute__((constructor));
static void ctrQuantizeInit(void) {
	unsigned int value;
	for(value = 0; value < 256u; value++) {
		g_quantize4[value] = (u8)((value * 15u + 127u) / 255u);
		g_quantize5[value] = (u8)((value * 31u + 127u) / 255u);
		g_quantize6[value] = (u8)((value * 63u + 127u) / 255u);
	}
}

/*
 * Between frames the GPU may still draw the last frame submitted while the engine runs its next update (see
 * ctrBeginFrame): memory that frame read (a texture, a vertex buffer) is only overwritten or freed once the GPU is done
 * with it. The next frame then starts early (ctrEnsureFrame), which waits for that; nothing waits in a frame, whose
 * draws only run after ctrEndFrame.
 */
void ctrWaitGpuIdle(void) {
	if(!g_inFrame) {
		ctrEnsureFrame();
	}
}

static void ctrTexWaitForGpu(const CtrGpuTexture * t) {
	if(t->drawnFrame == g_frames) {
		ctrWaitGpuIdle();
	}
}

unsigned int ctrGpuFrameTag(void) {
	return g_inFrame ? g_frames + 1 : 0;
}

void * ctrLinearAlloc(unsigned int bytes, size_t keepFree) {
	void * memory;
	if(keepFree > 0 && (size_t)linearSpaceFree() < (size_t)bytes + keepFree) {
		g_vbReserveRefusals++;
		return NULL;
	}
	memory = linearMemAlign(bytes, 16);
	if(memory) {
		g_vbLinearBytes += linearGetSize(memory);
		if(g_vbLinearBytes > g_vbLinearMost) {
			g_vbLinearMost = g_vbLinearBytes;
		}
		ctrLinearSample();
	}
	return memory;
}

size_t ctrLinearFreeBytes(void) {
	return (size_t)linearSpaceFree();
}

/* Linear memory, or a texture, freed once the GPU is done with the frame of its tag (ctrLinearFreeAfterGpu, ctrTexDestroy,
 * ctrFreeDeferred) */
typedef struct CtrDeferredFree {
	void * memory;      /* linear memory, or NULL */
	CtrGpuTexture * tex; /* a texture, or NULL */
	unsigned int tag;
} CtrDeferredFree;
static CtrDeferredFree * g_deferredFrees = NULL;
static int g_deferredFreeCount = 0;
static int g_deferredFreeCapacity = 0;
static bool g_deferredFreeLostLogged = false;

/* Never drawn, drawn two frames ago or earlier, or in the last frame once this one has started (and waited): the GPU
 * is done with the frame of this tag */
static bool ctrGpuDoneWith(unsigned int drawnTag) {
	return drawnTag == 0 || drawnTag < g_frames || (g_inFrame && drawnTag == g_frames);
}

static void ctrDeferFree(void * memory, CtrGpuTexture * tex, unsigned int tag, size_t bytes) {
	if(g_deferredFreeCount >= g_deferredFreeCapacity) {
		const int capacity = g_deferredFreeCapacity ? g_deferredFreeCapacity * 2 : 16;
		CtrDeferredFree * grown = (CtrDeferredFree *)realloc(g_deferredFrees, (size_t)capacity * sizeof(CtrDeferredFree));
		if(!grown) {
			/* Freed memory the GPU still reads could be handed out and overwritten: keep it */
			if(!g_deferredFreeLostLogged) {
				g_deferredFreeLostLogged = true;
				ctrDebugLog("arx: deferred free list full, linear memory leaked");
			}
			return;
		}
		g_deferredFrees = grown;
		g_deferredFreeCapacity = capacity;
	}
	g_deferredFrees[g_deferredFreeCount].memory = memory;
	g_deferredFrees[g_deferredFreeCount].tex = tex;
	g_deferredFrees[g_deferredFreeCount].tag = tag;
	g_deferredFreeCount++;
	g_deferredBytes += bytes;
}

void ctrLinearFreeAfterGpu(void * memory, unsigned int drawnTag) {
	size_t bytes;
	if(!memory) {
		return;
	}
	/* No longer the vertex buffers': counted as waiting for the GPU until it is freed */
	bytes = linearGetSize(memory);
	g_vbLinearBytes = g_vbLinearBytes > bytes ? g_vbLinearBytes - bytes : 0;
	if(ctrGpuDoneWith(drawnTag)) {
		linearFree(memory);
	} else {
		ctrDeferFree(memory, NULL, drawnTag, bytes);
	}
}

/* Linear memory for a texture that did not fit: the vertex buffers give back their spare and second blocks
 * (ctrLinearTrim) and, between frames, the frame announced by ctrBeginFrame starts if memory waits for the GPU: its
 * start waits for the GPU and frees that memory (ctrFreeDeferred), as ctrTexUpload starts it for a texture the last
 * frame drew with. True if anything was freed. */
static bool ctrLinearReclaim(void) {
	const u32 before = linearSpaceFree();
	g_linearReclaims++;
	ctrLinearTrim();
	if(!g_inFrame && g_deferredFreeCount > 0) {
		ctrWaitGpuIdle();
	}
	return linearSpaceFree() > before;
}

/* A texture's memory and description, once the GPU is done with it */
static void ctrTexFree(CtrGpuTexture * t) {
	size_t * bytes = t->vram ? &g_texVramBytes : &g_texLinearBytes;
	*bytes = *bytes > t->bytes ? *bytes - t->bytes : 0;
	g_texCount = g_texCount > 0 ? g_texCount - 1 : 0;
	bytes = &g_texFormatBytes[t->format];
	*bytes = *bytes > t->bytes ? *bytes - t->bytes : 0;
	g_texFormatCount[t->format] = g_texFormatCount[t->format] > 0 ? g_texFormatCount[t->format] - 1 : 0;
	free(t->staged);
	C3D_TexDelete(&t->tex); /* vramFree or linearFree after the address */
	free(t);
}

/*
 * VRAM uploads waiting for the GPU (ctrTexUpload), copied at the frame start and, while the frame has drawn nothing
 * yet, at its next ctrEnsureFrame calls (ctrTexCopyStagedBeforeDraws: a frame started early by ctrTryEnsureFrame, ADR
 * 0024, before the engine's update uploads textures). CTR_TEX_VRAM_STAGING_BYTES and CTR_TEX_VRAM_COPIES_PER_FRAME per
 * frame at most, both points together, staged in the frame's pool (ctrPoolTake: linear memory the GPU reads until the
 * next frame start; a copy that does not find room there waits for the next frame start, when the pool is empty).
 * The pool needs no more linear memory: a VRAM texture is there because linear memory ran out, and staging in fresh
 * linear blocks stalled every upload in a test with a smaller linear heap. Before the frame's first draw its command
 * list is still empty, so each copy is one GX queue entry ahead of the frame's work and of its clears (ctrIssueClears
 * relies on nothing splitting the command list); citro3d's queue holds 32 entries (the copies, up to 3 clears, the
 * command list and up to 3 transfers to the screens) and a full one stops the process (svcBreak in gxCmdQueueAdd).
 */
#define CTR_TEX_VRAM_STAGING_BYTES (256 * 1024)
#define CTR_TEX_VRAM_COPIES_PER_FRAME 8
static CtrGpuTexture * g_texUploadQueue = NULL;
/* What is left of this frame's copy budget, set at the frame start (ctrFreeDeferred) */
static size_t g_texCopyBytesLeft = 0;
static unsigned int g_texCopiesLeft = 0;
static void * ctrPoolTake(size_t bytes);

/* Take the texture out of g_texUploadQueue (if it is there), its staged texels kept */
static void ctrTexUnlinkUpload(CtrGpuTexture * t) {
	CtrGpuTexture ** link = &g_texUploadQueue;
	while(*link && *link != t) {
		link = &(*link)->nextUpload;
	}
	if(*link) {
		*link = t->nextUpload;
	}
	t->nextUpload = NULL;
}

static void ctrTexUnqueueUpload(CtrGpuTexture * t) {
	ctrTexUnlinkUpload(t);
	free(t->staged);
	t->staged = NULL;
	t->stagedStart = 0;
	t->stagedDone = 0;
}

/*
 * Inside a frame that has drawn nothing yet (the frame start, ctrTexCopyStagedBeforeDraws): copy staged texels into
 * VRAM textures, in queue order, within what is left of the frame's budget. An upload is copied from stagedStart to
 * the end of the texture, then from its start: an upload that replaced one still being copied (ctrTexUpload)
 * continues where that one stopped, so a texture uploaded again every frame (a font page that gets glyphs) still has
 * all its texels reached, and its first upload ends.
 */
static void ctrTexCopyStaged(void) {
	const unsigned int tag = ctrGpuFrameTag();
	while(g_texUploadQueue && g_texCopiesLeft > 0 && g_texCopyBytesLeft > 0) {
		CtrGpuTexture * t = g_texUploadQueue;
		/* Texture sizes and the budget are multiples of 64 bytes (an 8x8 tile of 8-bit texels, half of a 16-bit one):
		 * so is every chunk and every stagedStart, whole tiles at 16-byte aligned addresses, in the 16-byte units of
		 * the transfer engine */
		size_t at = t->stagedStart + t->stagedDone;
		size_t chunk = t->bytes - t->stagedDone;
		size_t poolStart = (g_vertexPoolUsed + 15u) & ~(size_t)15u;
		void * staging;
		if(at >= t->bytes) {
			at -= t->bytes;
		}
		if(chunk > t->bytes - at) {
			chunk = t->bytes - at; /* to the end of the texture, the rest from its start */
		}
		if(chunk > g_texCopyBytesLeft) {
			chunk = g_texCopyBytesLeft;
		}
		/* Room checked first: a refusal of ctrPoolTake counts as a draw dropped (pool dropped) */
		if(!g_vertexPool || poolStart + chunk > CTR_VERTEX_POOL_BYTES) {
			break; /* tried again at the next frame start */
		}
		staging = ctrPoolTake(chunk);
		g_texCopyBytesLeft -= chunk;
		g_texCopiesLeft--;
		memcpy(staging, t->staged + at, chunk);
		GSPGPU_FlushDataCache(staging, (u32)chunk);
		/* Inside the frame: queued (C3D_FrameSplit adds nothing, the command list is empty), run after ctrEndFrame */
		C3D_SyncTextureCopy((u32 *)staging, 0, (u32 *)((u8 *)t->tex.data + at), 0, (u32)chunk, 8);
		/* The GPU writes it in this frame: freed after it (ctrTexDestroy) */
		t->drawnFrame = tag;
		t->stagedDone += chunk;
		if(t->waiting) {
			/* Copies go on from where the last one stopped, from 0 since the texture was created: while waiting, `at`
			 * is where the unwritten end starts */
			t->unwritten = t->unwritten > chunk ? t->unwritten - chunk : 0;
			if(t->unwritten == 0) {
				/* Every texel reached in this frame's GPU work, which comes after the copies: the frame's draws may
				 * use it */
				t->waiting = false;
			}
		}
		if(t->stagedDone >= t->bytes) {
			g_texUploadQueue = t->nextUpload;
			t->nextUpload = NULL;
			free(t->staged);
			t->staged = NULL;
			t->stagedStart = 0;
			t->stagedDone = 0;
		}
	}
}

/* At the start of a frame, after the wait for the GPU: it is done with every earlier frame. Then the VRAM uploads. */
static void ctrFreeDeferred(void) {
	int i, kept = 0;
	ctrLinearSample(); /* the lowest point of the frame just ended */
	for(i = 0; i < g_deferredFreeCount; i++) {
		CtrDeferredFree * entry = &g_deferredFrees[i];
		if(entry->tag <= g_frames) {
			const size_t bytes = entry->memory ? linearGetSize(entry->memory) : entry->tex->bytes;
			g_deferredBytes = g_deferredBytes > bytes ? g_deferredBytes - bytes : 0;
			if(entry->memory) {
				linearFree(entry->memory);
			} else {
				ctrTexFree(entry->tex);
			}
		} else {
			g_deferredFrees[kept++] = *entry;
		}
	}
	g_deferredFreeCount = kept;
	g_texCopyBytesLeft = CTR_TEX_VRAM_STAGING_BYTES;
	g_texCopiesLeft = CTR_TEX_VRAM_COPIES_PER_FRAME;
	ctrTexCopyStaged();
}

/*
 * From ctrEnsureFrame: the VRAM uploads queued since the frame started, while it has drawn nothing (g_drawCalls,
 * reset at the frame start, counts the calls of ctrDrawBatch, the only writer of the frame's command list): a frame
 * started early (ctrTryEnsureFrame, at a vertex buffer write in the engine's update) would otherwise drop the draws
 * of a texture uploaded later in that update for one more frame. With a draw in the command list a copy would split
 * it (C3D_FrameSplit), ahead of the frame's clears (ctrIssueClears): those uploads wait for the next frame start.
 */
static void ctrTexCopyStagedBeforeDraws(void) {
	if(g_inFrame && g_drawCalls == 0 && g_texUploadQueue) {
		ctrTexCopyStaged();
	}
}

/* RGBA8 pixels (rows of width*4 bytes, top row first) to the texture's layout and format, at texels (the whole
 * texture) */
static void ctrTexTile(enum CtrTexFormat format, void * texels, const unsigned char * rgba, int width, int height) {
	u16 * dst = (u16 *)texels;
	u8 * dst8 = (u8 *)texels;
	unsigned int tilesPerRow = (unsigned int)width / 8;
	unsigned int x, y;
	for(y = 0; y < (unsigned int)height; y++) {
		for(x = 0; x < (unsigned int)width; x++) {
			/* v = 0 samples the last row in memory, so the image rows are stored bottom-up */
			unsigned int ty = (unsigned int)height - 1 - y;
			unsigned int tile = (ty / 8) * tilesPerRow + (x / 8);
			unsigned int index = tile * 64 + ctrMortonInTile(x, ty);
			const unsigned char * p = rgba + (y * (unsigned int)width + x) * 4;
			/* Each texel is a little-endian u16 or a byte, components from the high bits down in the order of the
			   format's name (the layouts tex3ds writes); grey formats take the red channel */
			switch(format) {
				case CTR_TEX_LA4: /* L in bits 7..4, A 3..0 */
					dst8[index] = (u8)((g_quantize4[p[0]] << 4) | g_quantize4[p[3]]);
					break;
				case CTR_TEX_L8:
					dst8[index] = p[0];
					break;
				case CTR_TEX_A8:
					dst8[index] = p[3];
					break;
				case CTR_TEX_RGBA4: /* R in bits 15..12, G 11..8, B 7..4, A 3..0 */
					dst[index] = (u16)((g_quantize4[p[0]] << 12) | (g_quantize4[p[1]] << 8) | (g_quantize4[p[2]] << 4)
					                   | g_quantize4[p[3]]);
					break;
				case CTR_TEX_RGBA5551: /* R in bits 15..11, G 10..6, B 5..1, A bit 0 */
					dst[index] = (u16)((g_quantize5[p[0]] << 11) | (g_quantize5[p[1]] << 6) | (g_quantize5[p[2]] << 1)
					                   | (p[3] >> 7));
					break;
				case CTR_TEX_LA8: /* L in the high byte, A in the low one */
					dst[index] = (u16)((p[0] << 8) | p[3]);
					break;
				case CTR_TEX_RGB565: /* R in bits 15..11, G 10..5, B 4..0 */
					dst[index] = (u16)((g_quantize5[p[0]] << 11) | (g_quantize6[p[1]] << 5) | g_quantize5[p[2]]);
					break;
			}
		}
	}
}

/* Every level of the texture at texels (its whole memory): the first from rgba, the others made from it, each in
 * place in rgba (the caller's scratch, overwritten). ctrTexHalveRgba may write over its source: the texel it writes
 * comes before the four it reads, and before every texel it reads later. This took two heap blocks per upload
 * (1.25 MiB for 1024x1024) before; there is no failure left. */
static void ctrTexTileLevels(CtrGpuTexture * t, void * texels, unsigned char * rgba, int width, int height) {
	const bool weighted = (t->format != CTR_TEX_RGB565 && t->format != CTR_TEX_L8);
	const bool binaryAlpha = (t->format == CTR_TEX_RGBA5551);
	int i;
	ctrTexTile(t->format, texels, rgba, width, height);
	for(i = 1; i <= t->tex.maxLevel; i++) {
		ctrTexHalveRgba(rgba, rgba, width, height, weighted, binaryAlpha);
		width /= 2;
		height /= 2;
		ctrTexTile(t->format, C3D_TexGetImagePtr(&t->tex, texels, i, NULL), rgba, width, height);
	}
}

bool ctrTexUpload(void * texPtr, unsigned char * rgba, int width, int height) {
	CtrGpuTexture * t = (CtrGpuTexture *)texPtr;
	if(!t || !rgba || width != (int)t->tex.width || height != (int)t->tex.height) {
		return false;
	}
	g_texUploads++;
	g_texUploadTexels += (unsigned int)(width * height);
	if(t->vram) {
		/* The CPU does not write VRAM: tiled into the heap, copied by the GPU before the next draws of a frame
		 * (ctrTexCopyStaged). Until the first upload has reached every texel the texture's draws are dropped; a later
		 * one replaces the content part by part over a frame or two, its draws see old and new texels meanwhile. */
		CtrGpuTexture ** link = &g_texUploadQueue;
		if(t->staged) {
			/* The last upload is still being copied: this one replaces its texels in the same heap block (the queue
			 * only reads them in ctrTexCopyStaged, on this thread, and the GPU reads the pool's copy) and continues the
			 * copy where it stopped, round the texture, rather than from 0 (see ctrTexCopyStaged). Back at the end of
			 * the queue, so that a texture uploaded every frame does not hold up the others. */
			t->stagedStart += t->stagedDone;
			if(t->stagedStart >= t->bytes) {
				t->stagedStart -= t->bytes;
			}
			t->stagedDone = 0;
			ctrTexUnlinkUpload(t);
		} else {
			t->staged = (unsigned char *)malloc(t->bytes);
			if(!t->staged) {
				g_texDropped++;
				ctrTexMemoryLog("not staged for VRAM (heap short)", width, height, t->format);
				return false;
			}
			t->stagedStart = 0;
			t->stagedDone = 0;
		}
		ctrTexTileLevels(t, t->staged, rgba, width, height);
		while(*link) {
			link = &(*link)->nextUpload;
		}
		*link = t;
		return true;
	}
	ctrTexWaitForGpu(t);
	ctrTexTileLevels(t, t->tex.data, rgba, width, height);
	GSPGPU_FlushDataCache(t->tex.data, (u32)t->bytes);
	return true;
}

static void ctrFlushBatch(void);

void ctrTexDestroy(void * texPtr) {
	CtrGpuTexture * t = (CtrGpuTexture *)texPtr;
	if(!t) {
		return;
	}
	if(g_batch.tex == texPtr) {
		/* The open batch draws with this texture (a font atlas page recreated mid-frame): ctrFlushBatch reads the
		 * texture's description, so the batch goes to the command buffer now */
		ctrFlushBatch();
		g_batch.tex = NULL;
	}
	if(g_applied.tex == texPtr) {
		g_applied.tex = NULL; /* bound again even if a new texture gets the same addresses */
	}
	ctrTexUnqueueUpload(t);
	if(ctrGpuDoneWith(t->drawnFrame)) {
		ctrTexFree(t);
	} else {
		/* This frame drew with it (its batches and the right eye's records point at it until the replay at its end,
		 * the GPU reads the texels after it), or the last one did and the GPU may still run it: freed at the next
		 * frame start, after the wait for the GPU */
		ctrDeferFree(NULL, t, t->drawnFrame, t->bytes);
	}
}

void ctrTexFormatLog(const char * when) {
	char formats[200];
	unsigned int heapUsed, linearFree;
	ctrMemoryKiB(&heapUsed, &linearFree);
	ctrTexFormatSummary(formats, sizeof(formats));
	/* Textures waiting for the GPU (ctrTexDestroy) are counted until they are freed, as "waiting for the gpu" */
	ctrDebugLog("arx: textures after %s: %u (linear %u KiB, vram %u KiB), KiB (count) by format: %s; linear free %u KiB, "
	            "vram free %u KiB, vb linear %u KiB, waiting for the gpu %u KiB",
	            when ? when : "?", g_texCount, (unsigned int)(g_texLinearBytes / 1024),
	            (unsigned int)(g_texVramBytes / 1024), formats, linearFree, (unsigned int)(vramSpaceFree() / 1024),
	            (unsigned int)(g_vbLinearBytes / 1024), (unsigned int)(g_deferredBytes / 1024));
}

/*
 * Stereo shift of one eye (eye: -1 left, +1 right, 0 none) for the batch's projection, as the `stereo`
 * uniform of both shaders. The camera moves by s = eye * e along the screen's x; in the clip space of the
 * screen that gives X' = X - f*s + (f*s/d)*W, where f is the batch's stereoScale, W the depth along the
 * view axis and d the convergence distance. The shift is affine even behind the eye, so GPU
 * clipping preserves shared planes across triangles. Rotated targets use y = -X:
 * y += stereo.x + stereo.y * W.
 */
static void ctrStereo(const CtrBatch * b, float eye, float stereo[3]) {
	const float shift = b->state.stereoScale * eye * g_eyeOffset;
	stereo[0] = shift;
	stereo[1] = -shift / CTR_STEREO_CONVERGENCE;
	stereo[2] = CTR_STEREO_NEAR_CLAMP;
}

/*
 * In the viewport's NDC an eye's image moves by P[0][0] * s * (1/d - 1/W): the stereoScale f is
 * P[0][0] * viewport width / screen width, and the NDC of the viewport are wider than the screen's by the
 * inverse ratio. Over all depths the largest magnitude over visible depths W >= near is at W = near (1/near - 1/d) or at infinity (1/d).
 */
float ctrStereoMaxImageShift(void) {
	const float nearShift = 1.f / CTR_STEREO_NEAR_CLAMP - 1.f / CTR_STEREO_CONVERGENCE;
	const float farShift = 1.f / CTR_STEREO_CONVERGENCE;
	return g_eyeOffset * (nearShift > farShift ? nearShift : farShift);
}

/*
 * Divided by P[0][0], the shift is s * (1/d - 1/W). For a portal and geometry beyond it,
 * the convergence term cancels and the relative shift is bounded by s / nearest. Clamp
 * nearest to the actual projection near plane: depths before it are clipped by the GPU.
 */
float ctrStereoRelativeImageShift(float nearest) {
	return g_eyeOffset / (nearest > CTR_STEREO_NEAR_CLAMP ? nearest : CTR_STEREO_NEAR_CLAMP);
}

/*
 * The batch's clip rectangle as the PICA scissor (decisions/0004-citro3d-renderer.md): mode, left, top, right, bottom
 * for C3D_SetScissor. The rasterizer works in the rotated target (240 wide, 400 or 320 tall, 800 for the wide top
 * screen) with the viewport of C3D_FrameDrawOn, and the clip space tilt (x' = Cy, y' = -Cx) puts the screen pixel
 * (x, y) at the target pixel (240 - y, k * (screenWidth - x)), k being 2 on the wide target and 1 otherwise. The
 * rectangle stays in screen pixels. C3D_FrameDrawOn (its C3D_SetViewport) turns the scissor off.
 */
static void ctrClipScissor(const CtrBatch * b, int scissor[5]) {
	const CtrDrawState * st = &b->state;
	const int screenWidth = (b->screen == 0) ? 400 : 320;
	const int k = (b->screen == 0 && g_topMode == CTR_TOP_WIDE) ? 2 : 1;
	int left = st->clipLeft < 0 ? 0 : st->clipLeft;
	int top = st->clipTop < 0 ? 0 : st->clipTop;
	int right = st->clipRight > screenWidth ? screenWidth : st->clipRight;
	int bottom = st->clipBottom > 240 ? 240 : st->clipBottom;
	if(right <= left || bottom <= top || (left == 0 && top == 0 && right == screenWidth && bottom == 240)) {
		scissor[0] = GPU_SCISSOR_DISABLE;
		scissor[1] = scissor[2] = scissor[3] = scissor[4] = 0;
		return;
	}
	scissor[0] = GPU_SCISSOR_NORMAL;
	scissor[1] = 240 - bottom;
	scissor[2] = (screenWidth - right) * k;
	scissor[3] = 240 - top;
	scissor[4] = (screenWidth - left) * k;
}

/* Hardware fog of a batch (decisions/0014-w-buffer-fog.md): the LUT maps the stored depth d (W-buffer, 1 = near,
 * 0 = far) to the fraction of the fragment's own colour, 1 above fogStart down to 0 at fogEnd, linearly in d, so
 * linearly in the view depth as the GL renderer's GL_LINEAR fog. Rebuilt and uploaded (132 command words) only
 * when the range changes; the mode and colour registers are written only when they change. */
static C3D_FogLut g_fogLut;
static bool g_fogLutValid = false;
static float g_fogLutStart = 0.f, g_fogLutEnd = 0.f;
static int g_fogModeApplied = -1;          /* 0 = off, 1 = on; -1 = not yet applied */
static u32 g_fogColorApplied = 0xFFFFFFFFu; /* register value 0x00BBGGRR */

static void ctrApplyFog(const CtrDrawState * st) {
	if(!st) {
		if(g_fogModeApplied != 0) {
			C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
			g_fogModeApplied = 0;
		}
		return;
	}
	if(!g_fogLutValid || g_fogLutStart != st->fogStart || g_fogLutEnd != st->fogEnd) {
		float data[256];
		float prev = 0.f;
		const float span = st->fogStart - st->fogEnd;
		int i;
		for(i = 0; i <= 128; i++) {
			const float d = (float)i / 128.f;
			float f = (span > 0.f) ? (d - st->fogEnd) / span : (d >= st->fogStart ? 1.f : 0.f);
			f = f < 0.f ? 0.f : (f > 1.f ? 1.f : f);
			if(i < 128) {
				data[i] = f;
			}
			if(i > 0) {
				data[i + 127] = f - prev;
			}
			prev = f;
		}
		FogLut_FromArray(&g_fogLut, data);
		C3D_FogLutBind(&g_fogLut);
		g_fogLutValid = true;
		g_fogLutStart = st->fogStart;
		g_fogLutEnd = st->fogEnd;
	}
	{
		const u32 color = ((st->fogColor >> 16) & 0xFFu) | (st->fogColor & 0xFF00u) | ((st->fogColor & 0xFFu) << 16);
		if(color != g_fogColorApplied) {
			C3D_FogColor(color);
			g_fogColorApplied = color;
		}
	}
	if(g_fogModeApplied != 1) {
		C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, false);
		g_fogModeApplied = 1;
	}
}

/*
 * Shader, uniforms, vertex source and fixed state of a batch, set only where they differ from the batch before
 * (g_applied): a citro3d setter makes it write the registers again before the next draw, even with the same values.
 */
static void ctrApplyBatchState(const CtrBatch * b, const C3D_Tex * tex, float eye) {
	const CtrDrawState * st = &b->state;
	const int world = b->format != CTR_VTX_TL28;
	float stereo[3];
	int scissor[5];
	int value;
	if(g_applied.program != world) {
		C3D_BindProgram(world ? &g_worldProgram : &g_program);
		C3D_SetAttrInfo(world ? &g_attrWorld : &g_attrTL);
		g_applied.program = world;
		g_flushCounts.programs++;
		/* The registers of this program's uniforms may hold the other program's uniforms or constants */
		g_applied.uniformsValid = false;
	}
	/*
	 * Vertex source. A full setup (C3D_GetBufInfo, BufInfo_Init, BufInfo_Add) makes citro3d write, at the next draw,
	 * GPUREG_ATTRIBBUFFERS_LOC and all 12 buffer configurations (C3Di_BufInfoBind, 40 command words) to change one
	 * offset, and almost every indexed batch has a base of its own (its indices count from it). So the full setup
	 * runs for the first source of a frame (g_applied forgotten), for a new format, and for a base the offset of the
	 * current setup cannot express; a new base in the same format is written in place, as picaGL does: buffer 0's
	 * offset, into the context's BufInfo and into GPUREG_ATTRIBBUFFER0_OFFSET. At every draw the GPU sees what a
	 * full setup would have left: the location (BufInfo_Init's constant base), buffer 0's flags (the next two
	 * registers, a function of the format) and buffers 1-11 (zero) are what the full setup of this format wrote this
	 * frame, and the offset is BufInfo_Add's (physical address minus the base). The context's BufInfo holds the same
	 * values, so a rebind citro3d does on its own (C3DiF_BufInfo, set after an APT resume) writes them again, and
	 * C3D_DrawElements reads the same base.
	 */
	if(b->vertices != g_applied.bufBase || b->format != g_applied.bufFormat) {
		C3D_BufInfo * buf = g_applied.bufInfo;
		bool moved = false;
		if(buf && b->format == g_applied.bufFormat) {
			const u32 pa = osConvertVirtToPhys(b->vertices);
			/* 0 for an address it does not know; past bit 27 the register's offset field ends (3dbrew) */
			if(pa >= buf->base_paddr && pa - buf->base_paddr <= 0x0FFFFFFFu) {
				buf->buffers[0].offset = pa - buf->base_paddr;
				GPUCMD_AddWrite(GPUREG_ATTRIBBUFFER0_OFFSET, buf->buffers[0].offset);
				g_flushCounts.bufBase++;
				moved = true;
			}
		}
		if(!moved) {
			int id;
			buf = C3D_GetBufInfo();
			BufInfo_Init(buf);
			switch(b->format) {
				case CTR_VTX_WORLD24:
					id = BufInfo_Add(buf, b->vertices, 24, 3, 0x210);
					break;
				case CTR_VTX_WORLD40:
					/* The two texture coordinate sets the shader does not read: 16 bytes of padding (permutation
					 * value 0xF), so that what the loader reads adds up to the stride */
					id = BufInfo_Add(buf, b->vertices, 40, 4, 0xF210);
					break;
				default:
					id = BufInfo_Add(buf, b->vertices, 28, 3, 0x210);
					break;
			}
			/* An address below the base is refused (-2) and leaves buffer 0 zeroed, flags included: the next base
			 * is set up in full again */
			g_applied.bufInfo = id == 0 ? buf : NULL;
			g_flushCounts.bufFull++;
		}
		g_applied.bufBase = b->vertices;
		g_applied.bufFormat = b->format;
	}
	if(!g_applied.uniformsValid || memcmp(g_applied.uniforms, b->uniforms, sizeof(g_applied.uniforms)) != 0) {
		if(world) {
			C3D_Mtx mtx;
			int r;
			for(r = 0; r < 4; r++) {
				mtx.r[r].x = b->uniforms[r * 4 + 0];
				mtx.r[r].y = b->uniforms[r * 4 + 1];
				mtx.r[r].z = b->uniforms[r * 4 + 2];
				mtx.r[r].w = b->uniforms[r * 4 + 3];
			}
			C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_worldMvpLoc, &mtx);
		} else {
			C3D_FVUnifSet(GPU_VERTEX_SHADER, g_mapLoc, b->uniforms[0], b->uniforms[1], b->uniforms[2], b->uniforms[3]);
			C3D_FVUnifSet(GPU_VERTEX_SHADER, g_depthLoc, b->uniforms[4], b->uniforms[5], b->uniforms[6], b->uniforms[7]);
		}
		memcpy(g_applied.uniforms, b->uniforms, sizeof(g_applied.uniforms));
	}
	ctrStereo(b, eye, stereo);
	if(!g_applied.uniformsValid || memcmp(g_applied.stereo, stereo, sizeof(stereo)) != 0) {
		C3D_FVUnifSet(GPU_VERTEX_SHADER, world ? g_worldStereoLoc : g_stereoLoc, stereo[0], stereo[1], stereo[2], 0.f);
		memcpy(g_applied.stereo, stereo, sizeof(stereo));
	}
	g_applied.uniformsValid = true;
	if(st->depthClear) {
		/* The test is enabled with ALWAYS (as picaGL's glClear) rather than disabled, so the depth write does not
		 * depend on how the PICA treats a disabled test; the colour mask is empty */
		value = 1 | (GPU_ALWAYS << 4) | (GPU_WRITE_DEPTH << 8);
	} else {
		/* Depth is stored as -z_clip (W-buffer, see C3D_DepthMap at init): closer fragments are larger, so GEQUAL passes them */
		value = (st->depthTest ? 1 : 0) | ((st->depthTest ? GPU_GEQUAL : GPU_ALWAYS) << 4)
		        | ((st->depthWrite ? GPU_WRITE_ALL : GPU_WRITE_COLOR) << 8);
	}
	if(value != g_applied.depth) {
		C3D_DepthTest((value & 1) != 0, (GPU_TESTFUNC)((value >> 4) & 0xF), (GPU_WRITEMASK)(value >> 8));
		g_applied.depth = value;
	}
	if(g_applied.cull != 0) {
		C3D_CullFace(GPU_CULL_NONE);
		g_applied.cull = 0;
	}
	/* Alpha cutout (colour-keyed hair, grates, foliage): like the GL alpha test, otherwise transparent texels paint black */
	value = (st->alphaTest != 0 && !st->depthClear) ? 1 : 0;
	if(value != g_applied.alphaTest) {
		C3D_AlphaTest(value != 0, GPU_GREATER, 0x7F);
		g_applied.alphaTest = value;
	}
	if(st->blendSrc != CTR_BLEND_ONE || st->blendDst != CTR_BLEND_ZERO) {
		g_flushCounts.blended++;
	} else if(value) {
		g_flushCounts.alphaTest++;
	} else {
		g_flushCounts.opaque++;
	}
	ctrApplyFog(st->fog != 0 && !st->depthClear ? st : NULL);
	value = st->blendSrc | (st->blendDst << 8);
	if(value != g_applied.blend) {
		const GPU_BLENDFACTOR src = ctrBlendFactor(st->blendSrc);
		const GPU_BLENDFACTOR dst = ctrBlendFactor(st->blendDst);
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, src, dst, src, dst);
		g_applied.blend = value;
	}
	ctrClipScissor(b, scissor);
	if(memcmp(scissor, g_applied.scissor, sizeof(scissor)) != 0) {
		C3D_SetScissor((GPU_SCISSORMODE)scissor[0], (u32)scissor[1], (u32)scissor[2], (u32)scissor[3], (u32)scissor[4]);
		memcpy(g_applied.scissor, scissor, sizeof(scissor));
	}
	/* Texture combiner as the GL renderer's stage 0 (GLTextureStage::setOp): disable keeps the vertex colour, select
	 * takes the texture alone, modulate multiplies texture and vertex colour, scaled by 2 or 4 (POLY_METAL is drawn
	 * with modulate 2x); by default the colour is modulated and the alpha is the texture's */
	value = tex ? (1 | ((st->colorOp & 7) << 1) | ((st->alphaOp & 7) << 4)) : 0;
	value |= st->darkness << 8;
	if(value != g_applied.texEnv) {
		C3D_TexEnv * env = C3D_GetTexEnv(0);
		C3D_TexEnvInit(env);
		if(tex) {
			ctrTexEnvOp(env, C3D_RGB, st->colorOp);
			ctrTexEnvOp(env, C3D_Alpha, st->alphaOp);
		} else {
			C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
			C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
		}
		/* Stage 0 produces c. Buffer its RGB for stage 2 (the buffer is delayed by one stage),
		 * square in stage 1, then interpolate with the original: c * (1-k) + c*c*k.
		 * Alpha passes through unchanged for cutouts and translucent world geometry. */
		C3D_TexEnvBufUpdate(C3D_RGB, st->darkness ? 1 : 0);
		env = C3D_GetTexEnv(1);
		C3D_TexEnvInit(env);
		if(st->darkness) {
			C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS, 0);
			C3D_TexEnvFunc(env, C3D_RGB, GPU_MODULATE);
		}
		env = C3D_GetTexEnv(2);
		C3D_TexEnvInit(env);
		if(st->darkness) {
			C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, GPU_CONSTANT);
			C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
			C3D_TexEnvFunc(env, C3D_RGB, GPU_INTERPOLATE);
			C3D_TexEnvColor(env, ((u32)st->darkness << 24) | 0xFFFFFFu);
		}
		g_applied.texEnv = value;
	}
	if(tex && (b->tex != g_applied.tex || tex->data != g_applied.texData || st->wrap != g_applied.texWrap)) {
		/* The wrap mode lives in the texture's parameters, which citro3d sends when the texture is bound: set them for
		 * this batch (all textures are powers of two, as GPU_REPEAT needs). citro3d reads the C3D_Tex during the next
		 * draw call, so a copy (right eye) is enough. */
		static const GPU_TEXTURE_WRAP_PARAM wraps[] = { GPU_REPEAT, GPU_MIRRORED_REPEAT, GPU_CLAMP_TO_EDGE };
		const int wrapIndex = (st->wrap >= CTR_WRAP_REPEAT && st->wrap <= CTR_WRAP_CLAMP) ? st->wrap : CTR_WRAP_REPEAT;
		C3D_TexSetWrap((C3D_Tex *)tex, wraps[wrapIndex], wraps[wrapIndex]);
		C3D_TexBind(0, (C3D_Tex *)tex);
		g_applied.tex = b->tex;
		g_applied.texData = tex->data;
		g_applied.texWrap = st->wrap;
		g_applied.texUnit = 1;
		g_flushCounts.texBinds++;
	} else if(!tex && g_applied.texUnit != 0) {
		/*
		 * An untextured batch (depth clear, UI fill) with a texture still bound: unbound, so that the unit does not
		 * fetch texels nobody reads. C3D_TexBind(0, NULL) makes citro3d's next draw clear the unit's enable bit in
		 * GPUREG_TEXUNIT_CONFIG (C3Di_UpdateContext enables the units with a texture only) and flush the texture
		 * cache. The picture is the same: this batch's TexEnv reads PRIMARY_COLOR only (above), stages 1-2 apply shadow contrast when enabled and 3-5 keep
		 * C3D_TexEnvInit's PREVIOUS, and the next textured batch binds its texture again (g_applied.tex forgotten).
		 */
		C3D_TexBind(0, NULL);
		g_applied.tex = NULL;
		g_applied.texData = NULL;
		g_applied.texWrap = -1;
		g_applied.texUnit = 0;
		g_flushCounts.texUnbinds++;
	}
}

/* Draw a batch on a target; `tex` may be NULL (vertex colour only) */
static void ctrDrawBatch(const CtrBatch * b, const C3D_Tex * tex, C3D_RenderTarget * target, float eye) {
	static const GPU_Primitive_t primitives[] = { GPU_TRIANGLES, GPU_TRIANGLE_STRIP, GPU_TRIANGLE_FAN };
	const GPU_Primitive_t primitive = primitives[b->primitive];

	if(target != g_drawTarget) {
		C3D_FrameDrawOn(target);
		g_drawTarget = target;
		ctrNoteTargetDrawn(target);
		g_applied.scissor[0] = -1; /* turned off by C3D_FrameDrawOn */
		g_flushCounts.targets++;
	}
	ctrApplyBatchState(b, tex, eye);

	if(b->indices) {
		C3D_DrawElements(primitive, b->count, C3D_UNSIGNED_SHORT, b->indices);
	} else {
		C3D_DrawArrays(primitive, b->first, b->count);
	}
	g_drawCalls++;
	g_drawnTriangles += (unsigned int)(b->primitive == CTR_PRIM_TRIANGLES ? b->count / 3 : (b->count > 2 ? b->count - 2 : 0));
}

/* Keep a top screen batch of a stereo frame for the right eye */
static void ctrRecordTopBatch(const CtrBatch * b) {
	CtrTopBatch * rec;
	if(g_topBatchCount >= g_topBatchCapacity) {
		int capacity = g_topBatchCapacity ? g_topBatchCapacity * 2 : 256;
		CtrTopBatch * grown;
		if(capacity > CTR_MAX_TOP_BATCHES) {
			capacity = CTR_MAX_TOP_BATCHES;
		}
		grown = (capacity > g_topBatchCapacity) ? (CtrTopBatch *)realloc(g_topBatches, (size_t)capacity * sizeof(CtrTopBatch)) : NULL;
		if(!grown) {
			if(!g_topBatchesFullLogged) {
				g_topBatchesFullLogged = true;
				ctrDebugLog("arx: stereo batch list full, right eye incomplete");
			}
			return;
		}
		g_topBatches = grown;
		g_topBatchCapacity = capacity;
	}
	rec = &g_topBatches[g_topBatchCount++];
	rec->batch = *b;
	if(b->tex) {
		/* A copy: the texture may be destroyed before the replay (its data is read by the GPU at frame end anyway) */
		rec->tex = ((const CtrGpuTexture *)b->tex)->tex;
	}
}

/* A right eye record found overwritten (ctrDrawRightEye), in at most 4 lines per run: where the journal is, the raw
 * words of the record from `format` to `count` (around `primitive`, the field the console saw overwritten) and the same
 * fields of the records next to it, to tell a stray write into one record from a journal that moved or was freed */
static void ctrLogBadRecord(int i) {
	enum { FirstByte = offsetof(CtrBatch, format), EndByte = offsetof(CtrBatch, count) + sizeof(g_batch.count) };
	const CtrTopBatch * rec = &g_topBatches[i];
	const void * batch = &rec->batch;
	u32 words[(EndByte - FirstByte) / sizeof(u32)];
	char before[48] = "none";
	char after[48] = "none";
	_Static_assert(sizeof(words) == 5 * sizeof(u32), "the line prints 5 words: format, primitive, vertices, first, count");
	if(g_badRecordsLogged >= 4) {
		return;
	}
	g_badRecordsLogged++;
	/* Bytes, not fields: the record's memory as it is, read without going through the struct's types */
	memcpy(words, (const unsigned char *)batch + FirstByte, sizeof(words));
	if(i > 0) {
		snprintf(before, sizeof(before), "format %08x primitive %08x", (unsigned int)rec[-1].batch.format,
		         (unsigned int)rec[-1].batch.primitive);
	}
	if(i + 1 < g_topBatchCount) {
		snprintf(after, sizeof(after), "format %08x primitive %08x", (unsigned int)rec[1].batch.format,
		         (unsigned int)rec[1].batch.primitive);
	}
	ctrDebugLog("arx: right eye record %d of %d overwritten, skipped: journal %p (capacity %d), record %p, screen %d, "
	            "words from format to count %08lx %08lx %08lx %08lx %08lx, record before: %s, after: %s",
	            i, g_topBatchCount, (const void *)g_topBatches, g_topBatchCapacity, (const void *)rec, rec->batch.screen,
	            (unsigned long)words[0], (unsigned long)words[1], (unsigned long)words[2], (unsigned long)words[3],
	            (unsigned long)words[4], before, after);
}

/* Stereo frame: the top screen batches again, on the right eye's target with the right eye's shift */
static unsigned int ctrDrawRightEye(void) {
	unsigned int drawn = 0;
	int i;
	for(i = 0; i < g_topBatchCount; i++) {
		CtrTopBatch * rec = &g_topBatches[i];
		/* The whole frame shares one command buffer (C3D_Init size): a cut right eye beats an overflow */
		if(gpuCmdBufOffset + CTR_REPLAY_CMD_WORDS > gpuCmdBufSize) {
			if(!g_rightEyeCutLogged) {
				g_rightEyeCutLogged = true;
				ctrDebugLog("arx: command buffer full, right eye incomplete");
			}
			break;
		}
		/* A record the left eye drew is always valid: a bad one means the heap was overwritten after it was
		 * recorded (seen once on the console as a data abort here). Skip it and leave a trace instead. */
		if(rec->batch.screen != 0 || rec->batch.primitive < CTR_PRIM_TRIANGLES || rec->batch.primitive > CTR_PRIM_FAN
		   || rec->batch.format < CTR_VTX_WORLD24 || rec->batch.format > CTR_VTX_TL28 || rec->batch.count <= 0
		   || !rec->batch.vertices) {
			ctrLogBadRecord(i);
			continue;
		}
		ctrDrawBatch(&rec->batch, rec->batch.tex ? &rec->tex : NULL, g_targetRight, 1.f);
		drawn++;
	}
	return drawn;
}

static void ctrFlushBatch(void) {
	CtrGpuTexture * t;
	u64 start;
	if(g_batch.count <= 0 || g_batch.screen < 0 || !g_targets[g_batch.screen]) {
		g_batch.count = 0;
		g_batch.screen = -1;
		return;
	}

	start = svcGetSystemTick();
	t = (CtrGpuTexture *)g_batch.tex;
	if(t) {
		t->drawnFrame = g_frames + 1;
	}
	if(g_batch.screen == 0 && g_stereo) {
		/* Left eye now, right eye from the record in ctrEndFrame */
		ctrDrawBatch(&g_batch, t ? &t->tex : NULL, g_targets[0], -1.f);
		ctrRecordTopBatch(&g_batch);
	} else {
		ctrDrawBatch(&g_batch, t ? &t->tex : NULL, g_targets[g_batch.screen], 0.f);
	}

	g_batch.count = 0;
	g_batch.screen = -1;
	start = svcGetSystemTick() - start;
	g_flushTicks += start;
	ctrProfileChargeChild("gpu flush", start);
}

/* `bytes` of this frame's pool at a 16-byte boundary; NULL if it is full (the rest of the frame's geometry that needs
 * the pool is dropped: it is only reset between frames) */
static void * ctrPoolTake(size_t bytes) {
	const size_t start = (g_vertexPoolUsed + 15u) & ~(size_t)15u;
	if(start + bytes > CTR_VERTEX_POOL_BYTES) {
		/* Counted in the memory line (pool dropped); the first one also has a line of its own */
		g_vertexPoolDropped++;
		if(!g_vertexPoolOverflowLogged) {
			g_vertexPoolOverflowLogged = true;
			ctrDebugLog("arx: vertex pool full, geometry dropped");
		}
		return NULL;
	}
	g_vertexPoolUsed = start + bytes;
	return (char *)g_vertexPool + start;
}

void * ctrGpuPoolAlloc(unsigned int bytes) {
	ctrEnsureFrame();
	if(!g_gpuReady || !g_inFrame) {
		return NULL;
	}
	return ctrPoolTake(bytes);
}

/* Add a draw to the open batch, or flush that one and open a new batch with it. Returns the frame tag, 0 if dropped. */
static unsigned int ctrEnqueue(const CtrDraw * d) {
	const size_t indexBytes = d->indices ? (size_t)d->nindices * sizeof(unsigned short) : 0;
	unsigned short * indices = NULL;
	bool append;
	ctrEnsureFrame();
	if(!g_gpuReady || !g_inFrame || d->screen < 0 || d->screen > 1 || !g_targets[d->screen]) {
		return 0; /* no frame (after an exit request) or no target: nothing to draw on */
	}
	if(!d->vertices || d->format < CTR_VTX_WORLD24 || d->format > CTR_VTX_TL28 || d->primitive < CTR_PRIM_TRIANGLES
	   || d->primitive > CTR_PRIM_FAN || (d->indices ? d->nindices <= 0 : (d->count <= 0 || d->first < 0))) {
		/* A caller's bug: a line at most every 2 s */
		const u64 now = osGetTime();
		if(g_drawRejectLogTime == 0 || now - g_drawRejectLogTime >= CTR_TEX_LOG_INTERVAL_MS) {
			ctrDebugLog("arx: draw rejected: vertices %p, format %d, primitive %d, first %d, count %d, indices %p (%d), frame "
			            "%u, %u such lines left out before", d->vertices, d->format, d->primitive, d->first, d->count,
			            (const void *)d->indices, d->nindices, g_frames, g_drawRejectSkipped);
			g_drawRejectLogTime = now;
			g_drawRejectSkipped = 0;
		} else {
			g_drawRejectSkipped++;
		}
		return 0;
	}
	if(d->tex && ((const CtrGpuTexture *)d->tex)->waiting) {
		return 0; /* a VRAM texture whose texels are not there yet (ctrTexCopyStaged): nothing rather than a white quad */
	}
	/* Only triangle lists can be joined: a strip or a fan would connect to the one before */
	append = g_batch.count > 0 && d->primitive == CTR_PRIM_TRIANGLES && g_batch.primitive == CTR_PRIM_TRIANGLES
	         && g_batch.screen == d->screen && g_batch.tex == d->tex && g_batch.format == d->format
	         && g_batch.vertices == d->vertices && (g_batch.indices != NULL) == (d->indices != NULL)
	         && ctrSameState(&g_batch.state, &g_drawState) && memcmp(g_batch.uniforms, d->uniforms, sizeof(g_batch.uniforms)) == 0;
	if(append) {
		if(d->indices) {
			/* This draw's indices go right after the batch's, at the top of the pool */
			append = (const char *)(g_batch.indices + g_batch.count) == (const char *)g_vertexPool + g_vertexPoolUsed
			         && g_vertexPoolUsed + indexBytes <= CTR_VERTEX_POOL_BYTES;
		} else {
			append = g_batch.first + g_batch.count == d->first;
		}
	}
	if(!append) {
		ctrFlushBatch();
	}
	if(d->indices) {
		if(append) {
			indices = (unsigned short *)((char *)g_vertexPool + g_vertexPoolUsed);
			g_vertexPoolUsed += indexBytes;
		} else {
			indices = (unsigned short *)ctrPoolTake(indexBytes);
			if(!indices) {
				return 0;
			}
		}
		memcpy(indices, d->indices, indexBytes);
	}
	if(append) {
		g_batch.count += d->indices ? d->nindices : d->count;
	} else {
		g_batch.screen = d->screen;
		g_batch.tex = d->tex;
		g_batch.state = g_drawState;
		g_batch.format = d->format;
		g_batch.primitive = d->primitive;
		g_batch.vertices = d->vertices;
		g_batch.first = d->indices ? 0 : d->first;
		g_batch.count = d->indices ? d->nindices : d->count;
		g_batch.indices = indices;
		memcpy(g_batch.uniforms, d->uniforms, sizeof(g_batch.uniforms));
	}
	return g_frames + 1;
}

/* The ticks of the frame start waits and the flushes so far. ctrGpuDraw, which only the engine's submits call, takes
 * what it adds of them out of the submit time (ctrSubmitEnd): the summary line reports each of them once. */
static u64 ctrNestedTicks(void) {
	return g_gpuWaitTicks + g_flushTicks;
}

unsigned int ctrGpuDraw(const CtrDraw * draw) {
	const u64 nested = ctrNestedTicks();
	const unsigned int tag = draw ? ctrEnqueue(draw) : 0;
	g_submitNestedTicks += ctrNestedTicks() - nested;
	return tag;
}

/* One vertex of the CTR_VTX_TL28 layout (TexturedVertex) */
typedef struct CtrTLVertex {
	float x, y, z, w;
	u32 color;
	float u, v;
} CtrTLVertex;

void ctrGpuClearDepth(int screen, float left, float top, float right, float bottom, float z) {
	/* No parallax (stereoScale 0): the right eye's replay clears the same rectangle */
	/* No clip rectangle either: the quad is the rectangle, the GL renderer's clears ignore the viewport and the scissor too */
	/* depthWrite 1, blending ONE, ZERO, depthClear 1, the rest 0 (CtrDrawState order) */
	static const CtrDrawState clearState = { 0, 1, CTR_BLEND_ONE, CTR_BLEND_ZERO, 0, 0.f, 1, 0, 0, 0, 0, 0, 0.f, 0.f, 0,
	                                         CTR_WRAP_REPEAT, 2, 1, 0 };
	const float corners[6][2] = { { left, top }, { right, top }, { right, bottom }, { left, top }, { right, bottom }, { left, bottom } };
	CtrDrawState saved = g_drawState;
	CtrTLVertex * quad = (CtrTLVertex *)ctrGpuPoolAlloc(6 * sizeof(CtrTLVertex));
	CtrDraw draw;
	int i;
	if(!quad) {
		return;
	}
	/* Already in the screen's clip space: map = (1, 0, 1, 0) keeps x and y, depth = 0 gives z_clip = z' - w, so
	 * z' = z + 1 with w = 1 (flat) */
	for(i = 0; i < 6; i++) {
		quad[i].x = corners[i][0];
		quad[i].y = corners[i][1];
		quad[i].z = z + 1.f;
		quad[i].w = 1.f;
		quad[i].color = 0;
		quad[i].u = 0.f;
		quad[i].v = 0.f;
	}
	memset(&draw, 0, sizeof(draw));
	draw.screen = screen;
	draw.format = CTR_VTX_TL28;
	draw.primitive = CTR_PRIM_TRIANGLES;
	draw.vertices = quad;
	draw.count = 6;
	draw.uniforms[0] = 1.f;
	draw.uniforms[2] = 1.f;
	g_drawState = clearState;
	ctrEnqueue(&draw);
	g_drawState = saved;
}

void ctrSetWideEnabled(bool enabled) {
	g_wideEnabled = enabled;
}

bool ctrIsWideFrame(void) {
	return g_topMode == CTR_TOP_WIDE;
}

bool ctrCopyTopScreenRGB(unsigned char * rgb, unsigned int width, unsigned int height) {
	if(!rgb || !width || !height) return false;
	ctrEnsureFrame();
	u16 rotatedWidth = 0, rotatedHeight = 0;
	u8 * framebuffer = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &rotatedWidth, &rotatedHeight);
	if(!framebuffer || !rotatedWidth || !rotatedHeight) return false;
	GSPGPU_InvalidateDataCache(framebuffer, 3u * rotatedWidth * rotatedHeight);
	for(unsigned int y = 0; y < height; y++) {
		for(unsigned int x = 0; x < width; x++) {
			unsigned int sx = x * rotatedHeight / width;
			unsigned int sy = y * rotatedWidth / height;
			const u8 * pixel = framebuffer + 3 * (sx * rotatedWidth + rotatedWidth - 1 - sy);
			u8 * dest = rgb + 3 * (y * width + x);
			dest[0] = pixel[2]; dest[1] = pixel[1]; dest[2] = pixel[0];
		}
	}
	return true;
}

/*
 * Mode of the top screen for this frame, from the 3D slider read in ctrBeginFrame: stereo above 0, otherwise wide
 * if possible, mono if not. The adaptive stereo (ctrAdaptiveStereoUpdate) can bring the depth down to 0 with the
 * slider above 0: that frame is mono, never wide, so that the mode does not switch between wide and stereo as the
 * depth comes back. A change goes to libctru and to the top screen output right after C3D_FrameBegin
 * (ctrStartFrame), which has waited for the previous frame's queue and so for its swap request (citro3d's queue
 * callback). Both take effect with
 * the next top screen swap, this frame's if it draws on the top screen: C3D_FrameEnd transfers the target linked
 * here into the framebuffer as laid out by the mode set here, all of the part that mode shows, and the swap presents
 * it with that mode. Until then the screen keeps the last frame presented, with its own mode.
 */
static void ctrSetTopMode(void) {
	const u64 now = osGetTime();
	CtrTopMode mode = CTR_TOP_MONO;
	C3D_RenderTarget * target;
	if(g_targetRight && g_slider > 0.f) {
		if(g_sliderEff > 0.f) {
			mode = CTR_TOP_STEREO;
		}
		g_lastStereoTime = now;
	} else if(g_targetWide && g_wideEnabled && now - g_lastStereoTime >= CTR_WIDE_DELAY_MS) {
		mode = CTR_TOP_WIDE;
	}
	g_topMode = mode;
	if(mode == g_topModeDisplay) {
		return;
	}
	/* gfxSet3D and gfxSetWide set the same libctru mode: the last call wins (gfxSet3D(false) is the 2D mode) */
	if(mode == CTR_TOP_WIDE) {
		gfxSetWide(true);
	} else {
		gfxSet3D(mode == CTR_TOP_STEREO);
	}
	target = (mode == CTR_TOP_WIDE) ? g_targetWide : g_targetNarrow;
	if(target != g_targets[0]) {
		/* citro3d has one output slot per screen and eye: linking this target unlinks the other one, so the frame
		 * transfers only the target drawn on. Inside a frame the link does not wait for the GPU. */
		C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT, CTR_DISPLAY_TRANSFER_FLAGS);
		g_targets[0] = target;
	}
	g_topModeDisplay = mode;
	ctrDebugLog("arx: top screen mode %s (3D slider %d%%, depth %d%%)", g_topModeNames[mode], (int)(g_slider * 100.f + .5f),
	            (int)(g_sliderEff * 100.f + .5f));
}

/* One VBlank of the 3DS screens (59.83 Hz) in system ticks */
#define CTR_VBLANK_TICKS ((u64)SYSCLOCK_ARM11 * 16713u / 1000000u)
/* svcGetSystemTick when the last frame started (after its waits); 0 before the first one */
static u64 g_frameStartTick = 0;

/*
 * Adaptive stereo (ctrSetAdaptiveStereoEnabled). The 3D slider is the most depth there is; the depth used is the
 * slider times k (g_stereoK, 0..1). Only the right eye costs time, and it is drawn at any k above 0: k only fades the
 * depth out and in (CTR_ADAPTIVE_RAMP_S for the whole way) so that the switch does not jump. The decision is binary:
 * - off: the smoothed frame time above 1/25 s for CTR_ADAPTIVE_SLOW_MS. A level is entered with stereo on.
 * - probe: stereo back on to try, once the smoothed mono frame time has been at most 1/30 s for CTR_ADAPTIVE_HOLD_MS
 *   on end and k has been 0 for at least the backoff. The probe is judged from CTR_ADAPTIVE_PROBE_SKIP_MS (k on its
 *   way up) to CTR_ADAPTIVE_PROBE_MS after its start. It fails, and stereo goes off again, as soon as the rule for off
 *   holds with a slow stretch begun in that time, or if the smoothed frame time is above 1/25 s at its end: the
 *   backoff doubles (5, 10, 20, 40, then 60 s). Otherwise it passes: stereo stays on and the backoff is 5 s again.
 * - the backoff is 5 s again too at a level entry, when the camera enters another room (ctrAdaptiveStereoNoteRoom:
 *   another load), and when for CTR_ADAPTIVE_BACKOFF_RESET_MS past its end no probe has come (the mono frame rate
 *   held them back). Counted from the end of the backoff, not from the last probe: else the 60 s cap would not hold.
 * - the price of the right eye, for the trace only: the smoothed (stereo) frame time at a switch off minus the
 *   smoothed mono frame time CTR_ADAPTIVE_SETTLE_MS after k has reached 0. It holds waits for the GPU that mono
 *   partly hides, so it is too high to predict stereo by.
 * The smoothed frame time is an exponential moving average of the time between frame announcements (ctrBeginFrame),
 * time constant CTR_ADAPTIVE_EMA_S. Intervals over CTR_ADAPTIVE_MAX_INTERVAL_MS (loads, hitches) are left out and
 * restart the timers, and so is the first CTR_ADAPTIVE_GRACE_MS after each engagement. Engaged: enabled, a level drawn
 * (ctrSetAdaptiveStereoActive), a right eye target and the slider above 0. Not engaged, k stays as it is and the
 * slider is used as it is: the game does not interfere with menus, cinematics and loading screens.
 * Floating point only in the arithmetic: the trace gets integers (see ctrDebugLog).
 */
#define CTR_MS_TO_TICKS(ms) ((u64)SYSCLOCK_ARM11 * (u64)(ms) / 1000u)
#define CTR_ADAPTIVE_SLOW_FRAME_S (1.f / 25.f)
#define CTR_ADAPTIVE_FAST_FRAME_S (1.f / 30.f)
#define CTR_ADAPTIVE_EMA_S .5f
#define CTR_ADAPTIVE_RAMP_S .5f
/* A slow frame moves k by at most this much time's worth: no visible jump */
#define CTR_ADAPTIVE_RAMP_MAX_STEP_S .1f
#define CTR_ADAPTIVE_MAX_INTERVAL_MS 250
#define CTR_ADAPTIVE_GRACE_MS 1000
#define CTR_ADAPTIVE_SLOW_MS 1000
#define CTR_ADAPTIVE_SETTLE_MS 2000
#define CTR_ADAPTIVE_HOLD_MS 5000
#define CTR_ADAPTIVE_PROBE_MS 3000
/* The fade in of a probe (CTR_ADAPTIVE_RAMP_S): not judged */
#define CTR_ADAPTIVE_PROBE_SKIP_MS 500
#define CTR_ADAPTIVE_BACKOFF_MIN_S 5u
#define CTR_ADAPTIVE_BACKOFF_MAX_S 60u
#define CTR_ADAPTIVE_BACKOFF_RESET_MS 60000u

/* ctrSetAdaptiveStereoEnabled, ctrSetAdaptiveStereoActive; engaged at the last ctrBeginFrame */
static bool g_adaptiveEnabled = true;
static bool g_adaptiveActive = false;
static bool g_adaptiveEngaged = false;
/* The depth factor, and where it is headed: 1 (right eye on) or 0 (off); on for a probe not judged yet */
static float g_stereoK = 1.f;
static bool g_stereoOn = true;
static bool g_probing = false;
/* System ticks (0: none) of the last ctrBeginFrame, of the last engagement (the grace), since when the smoothed frame
 * rate is below 25 fps, since when the smoothed mono frame rate is 30 fps or more, of the start of the probe, and when
 * k reached 0 after the last switch off */
static u64 g_adaptivePrevTick = 0;
static u64 g_adaptiveEngageTick = 0;
static u64 g_slowSince = 0;
static u64 g_fastSince = 0;
static u64 g_probeTick = 0;
static u64 g_stereoZeroTick = 0;
/* Smoothed frame time in seconds (0: no interval yet), and its stereo value at the last switch off */
static float g_frameEmaS = 0.f;
static float g_stereoEmaS = 0.f;
/* The price of the right eye in seconds (the trace only): known once measured, pending between a switch off and its
 * measurement */
static float g_rightEyeCostS = 0.f;
static bool g_rightEyeCostKnown = false;
static bool g_rightEyeCostPending = false;
static unsigned int g_backoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
/* The camera's room at the last ctrAdaptiveStereoNoteRoom (-1: none since the level entry) */
static int g_adaptiveRoom = -1;
/* Probes started, and failed, since the last frame summary line */
static unsigned int g_probes = 0;
static unsigned int g_probesFailed = 0;

/*
 * Adaptive quality (ctrSetAdaptiveQualityEnabled): the load regulator after the adaptive stereo. One factor s, the
 * render depth scale (ctrRenderDepthScale, CTR_RENDER_DEPTH_MIN..1), sets all it gives up: the camera depth the
 * engine draws with (the far clip, the fog and with them the rooms the portal culling walks), and below 1 also the
 * particles (ctrParticleCap, from all of them at 1 down to CTR_PARTICLE_CAP_MIN at CTR_RENDER_DEPTH_DEEP), the skinning
 * of far NPCs (ctrFarAnimPeriod beyond ctrFarAnimDistance) and how often the map dots are worked out
 * (ctrMiniMapDotPeriod). At s = 1 the picture is the usual one.
 * - (2026-10-21) up from 26 fps held 3 s instead of 30 fps for 5 s, and beyond 1 up to CTR_RENDER_DEPTH_MAX: see
 *   CTR_QUALITY_UP_FRAME_S and CTR_RENDER_DEPTH_MAX; the lines below give the first rules.
 * - down: the smoothed frame rate below 22 fps for CTR_ADAPTIVE_SLOW_MS brings s down by CTR_QUALITY_DOWN_PER_S
 *   a second as long as it lasts, to CTR_RENDER_DEPTH_DEEP. Between 22 and 30 fps s holds. Below it (the deep steps,
 *   see CTR_RENDER_DEPTH_MIN) the same with 15 fps and half the rate, down to CTR_RENDER_DEPTH_MIN; there s holds
 *   between 15 and 22 fps and comes back by steps of CTR_QUALITY_DEEP_STEP from 22 fps.
 * - up, by probes: the smoothed frame rate at 30 fps or more for CTR_ADAPTIVE_HOLD_MS and s not lowered for at least
 *   the backoff (5 s) raise s by one step (CTR_QUALITY_STEP, faded in over CTR_QUALITY_STEP_RAMP_S). The probe is
 *   judged as a stereo one: below 22 fps from CTR_ADAPTIVE_PROBE_SKIP_MS on (the rule for down, or at its end after
 *   CTR_ADAPTIVE_PROBE_MS) fails it: the step fades back out and the backoff doubles (5, 10, 20, 40, then 60 s).
 *   A passed probe keeps its step, and the next step follows once the 30 fps have held for CTR_ADAPTIVE_HOLD_MS (if
 *   they held through the probe, at once). The backoff is 5 s again at a level entry, in another room
 *   (ctrAdaptiveStereoNoteRoom) and CTR_ADAPTIVE_BACKOFF_RESET_MS past its end without s lowered again.
 * - after the stereo: s goes down only in frames without a right eye (the adaptive stereo has brought k to 0, or the
 *   3D slider is at 0) or with the stereo the player fixed (adaptive stereo off); it stands still while k fades or a
 *   stereo probe runs (never two of them at once), and the stereo probes wait for s = 1 (ctrQualityAtFull): what went
 *   last comes back first.
 * The smoothed frame time, the grace, the long intervals and the engagement (a level drawn, see
 * ctrSetAdaptiveStereoActive) are as for the adaptive stereo, with an average of its own: it runs with the 3D slider at
 * 0 too.
 */
/* The lowest render depth scale (owner decision 20.10, decisions/0033-town-perf.md: down to 30 %, below 50 % only
 * when the frame rate stays very low): the lower, the fewer rooms the portal culling walks on a heavy scene (its CPU
 * time grows with them) and the nearer the fog. Down to CTR_RENDER_DEPTH_DEEP the rules are those of 0027; below it
 * (the deep steps 45, 40, 35, 30 %) s goes down only under CTR_QUALITY_VERY_SLOW_FRAME_S, by half the rate, and comes
 * back by probes of CTR_QUALITY_DEEP_STEP once CTR_QUALITY_SLOW_FRAME_S has held (failed under the very slow rate). */
#define CTR_RENDER_DEPTH_MIN .3f
#define CTR_RENDER_DEPTH_DEEP .5f
#define CTR_QUALITY_SLOW_FRAME_S (1.f / 22.f)
#define CTR_QUALITY_VERY_SLOW_FRAME_S (1.f / 15.f)
/* Lowering: this much of s a second (half of it below CTR_RENDER_DEPTH_DEEP) */
#define CTR_QUALITY_DOWN_PER_S .1f
/* One probe's step up (CTR_QUALITY_DEEP_STEP below CTR_RENDER_DEPTH_DEEP), and the time a step of .1 fades in (and
 * back out if it fails); the steps fade at the same speed, a deep one in half the time */
#define CTR_QUALITY_STEP .1f
#define CTR_QUALITY_DEEP_STEP .05f
#define CTR_QUALITY_STEP_RAMP_S .5f
/* Up (owner's report 2026-10-21: «FPS хватает, а туман не отходит»: at 22-29 fps the old rule of 30 fps for 5 s kept
 * s at 50 % for good): a probe once CTR_QUALITY_UP_FRAME_S has held for CTR_QUALITY_UP_HOLD_MS (from a deep step
 * CTR_QUALITY_SLOW_FRAME_S); it still fails below CTR_QUALITY_SLOW_FRAME_S, and the gap between the two keeps the
 * hysteresis. The backoff goes back to its least once CTR_QUALITY_UP_FRAME_S has held CTR_QUALITY_STABLE_RESET_MS. */
#define CTR_QUALITY_UP_FRAME_S (1.f / 26.f)
#define CTR_QUALITY_UP_HOLD_MS 3000u
#define CTR_QUALITY_STABLE_RESET_MS 20000u
/* Beyond the usual depth with a large surplus: up to CTR_RENDER_DEPTH_MAX by probes of CTR_QUALITY_STEP once
 * CTR_QUALITY_EXTRA_FRAME_S has held CTR_QUALITY_EXTRA_HOLD_MS (not while the adaptive stereo has given up the
 * right eye: that comes back first); back to 1 below CTR_QUALITY_EXTRA_SLOW_FRAME_S for a second (a probe fails
 * there too). Nothing changes at s <= 1. */
#define CTR_RENDER_DEPTH_MAX 1.3f
#define CTR_QUALITY_EXTRA_FRAME_S (1.f / 40.f)
#define CTR_QUALITY_EXTRA_HOLD_MS 10000u
#define CTR_QUALITY_EXTRA_SLOW_FRAME_S (1.f / 30.f)
/* s at or below this skins far NPCs every third frame instead of every other (the deepest steps, 35 and 30 %) */
#define CTR_FAR_ANIM_THIRD_DEPTH .375f
/* NPCs farther than this times s from the camera are skinned at the reduced rate (owner decision 20.10: it follows
 * the render depth; at a fixed 1500 the fog of the lowest steps hid nearly all of them) */
#define CTR_FAR_ANIM_DISTANCE 1500.f
/* The particle cap at the lowest s (ctrParticleCap) */
#define CTR_PARTICLE_CAP_MIN 600u
/* The particle cap at CTR_RENDER_DEPTH_MIN */
#define CTR_PARTICLE_CAP_DEEP_MIN 300u

/* ctrSetAdaptiveQualityEnabled; engaged at the last ctrBeginFrame */
static bool g_qualityEnabled = true;
static bool g_qualityEngaged = false;
/* s, where it is headed (a probe's step, its fade back), and where the probe under way started */
static float g_depthScale = 1.f;
static float g_depthTarget = 1.f;
static float g_depthProbeFrom = 1.f;
static bool g_depthProbing = false;
/* s on its way down (the slow rule): its end is traced */
static bool g_depthFalling = false;
/* System ticks (0: none) of the last ctrBeginFrame, of the last engagement, since when the smoothed frame rate is below
 * 22 fps, since when it is 30 fps or more, of the start of the probe, and when s last went down */
static u64 g_qualityPrevTick = 0;
static u64 g_qualityEngageTick = 0;
static u64 g_depthSlowSince = 0;
static u64 g_depthFastSince = 0;
/* Since when the smoothed frame rate is 22 fps or more, for the probes up from a deep step */
static u64 g_depthDeepFastSince = 0;
/* Since when the smoothed frame rate is CTR_QUALITY_UP_FRAME_S or better, and CTR_QUALITY_EXTRA_FRAME_S or better */
static u64 g_depthUpSince = 0;
static u64 g_depthExtraSince = 0;
static u64 g_depthProbeTick = 0;
static u64 g_depthDownTick = 0;
static float g_qualityEmaS = 0.f;
static unsigned int g_depthBackoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
/* Since the last frame summary line: probes started and failed, particles refused, far NPC skinnings skipped and the
 * passes over the NPCs; the largest particle count asked about (ctrParticleCap) */
static unsigned int g_depthProbes = 0;
static unsigned int g_depthProbesFailed = 0;
static unsigned int g_particlesRefused = 0;
static unsigned int g_farAnimSkipped = 0;
static unsigned int g_farAnimPasses = 0;
static unsigned int g_particleCapMost = 0;

/* A non-negative quantity in tenths, rounded: tenths of a frame rate, of a millisecond (seconds x 1000) */
static unsigned int ctrFloatTenths(float value) {
	return value > 0.f ? (unsigned int)(value * 10.f + .5f) : 0u;
}

static unsigned int ctrFpsTenths(float frameS) {
	return frameS > 0.f ? ctrFloatTenths(1.f / frameS) : 0u;
}

/* The smoothed frame time after one more interval (0: none yet), time constant CTR_ADAPTIVE_EMA_S */
static float ctrFrameEma(float emaS, float dtS) {
	return (emaS > 0.f) ? emaS + (dtS - emaS) * dtS / (CTR_ADAPTIVE_EMA_S + dtS) : dtS;
}

/* The adaptive quality gives nothing up: the stereo probes may run (what the regulator gave up last comes back first) */
static bool ctrQualityAtFull(void) {
	return !g_qualityEnabled || (g_depthScale >= 1.f && g_depthTarget >= 1.f && !g_depthProbing);
}

void ctrSetAdaptiveStereoEnabled(bool enabled) {
	g_adaptiveEnabled = enabled;
}

void ctrSetAdaptiveStereoActive(bool active) {
	g_adaptiveActive = active;
}

void ctrAdaptiveStereoReset(void) {
	g_stereoK = 1.f;
	g_stereoOn = true;
	g_probing = false;
	g_adaptiveEngaged = false;
	g_slowSince = 0;
	g_fastSince = 0;
	g_probeTick = 0;
	g_stereoZeroTick = 0;
	g_frameEmaS = 0.f;
	g_stereoEmaS = 0.f;
	g_rightEyeCostS = 0.f;
	g_rightEyeCostKnown = false;
	g_rightEyeCostPending = false;
	g_backoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
	g_adaptiveRoom = -1;
}

void ctrAdaptiveStereoNoteRoom(int room) {
	if(room < 0) {
		return;
	}
	if(g_adaptiveRoom >= 0 && room != g_adaptiveRoom) {
		/* Another room, another load: the failed probes behind the backoff say little about it */
		if(g_adaptiveEnabled && g_backoffS != CTR_ADAPTIVE_BACKOFF_MIN_S) {
			g_backoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
			ctrDebugLog("arx: adaptive stereo: backoff reset (room %d)", room);
		}
		if(g_qualityEnabled && g_depthBackoffS != CTR_ADAPTIVE_BACKOFF_MIN_S) {
			g_depthBackoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
			ctrDebugLog("arx: render depth: backoff reset (room %d)", room);
		}
	}
	g_adaptiveRoom = room;
}

/* Stereo off from this frame on (k fades to 0); the smoothed stereo frame time is kept for the price of the right eye */
static void ctrAdaptiveStereoOff(void) {
	g_stereoOn = false;
	g_probing = false;
	g_stereoZeroTick = 0;
	g_stereoEmaS = g_frameEmaS;
	g_rightEyeCostPending = true;
	g_slowSince = 0;
	g_fastSince = 0;
}

/* Called by ctrBeginFrame with the slider just read: moves k for the frame being announced */
static void ctrAdaptiveStereoUpdate(void) {
	const u64 now = svcGetSystemTick();
	const u64 interval = g_adaptivePrevTick != 0 ? now - g_adaptivePrevTick : 0;
	float dtS, step;
	g_adaptivePrevTick = now;
	if(!g_adaptiveEnabled || !g_adaptiveActive || !g_targetRight || g_slider <= 0.f) {
		g_adaptiveEngaged = false;
		return;
	}
	if(!g_adaptiveEngaged) {
		/* A level drawn again, or the slider back above 0: the average starts anew once the grace is over, and a probe
		 * under way is judged anew */
		g_adaptiveEngaged = true;
		g_adaptiveEngageTick = now;
		g_frameEmaS = 0.f;
		g_slowSince = 0;
		g_fastSince = 0;
		if(g_probing) {
			g_probeTick = now;
		}
		return;
	}
	dtS = (float)interval / (float)SYSCLOCK_ARM11;
	/* Fade k toward the decision */
	step = (dtS < CTR_ADAPTIVE_RAMP_MAX_STEP_S ? dtS : CTR_ADAPTIVE_RAMP_MAX_STEP_S) / CTR_ADAPTIVE_RAMP_S;
	if(g_stereoOn) {
		g_stereoK = (g_stereoK + step < 1.f) ? g_stereoK + step : 1.f;
	} else if(g_stereoK > 0.f) {
		g_stereoK = (g_stereoK - step > 0.f) ? g_stereoK - step : 0.f;
		if(g_stereoK == 0.f) {
			/* From this frame on the right eye is not drawn */
			g_stereoZeroTick = now;
		}
	}
	if(now - g_adaptiveEngageTick < CTR_MS_TO_TICKS(CTR_ADAPTIVE_GRACE_MS)) {
		return;
	}
	if(interval > CTR_MS_TO_TICKS(CTR_ADAPTIVE_MAX_INTERVAL_MS)) {
		g_slowSince = 0;
		g_fastSince = 0;
		return;
	}
	g_frameEmaS = ctrFrameEma(g_frameEmaS, dtS);
	if(g_stereoOn) {
		/* A probe is judged once k is up, and decided at its end at the latest */
		const bool judged = !g_probing || now - g_probeTick >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_PROBE_SKIP_MS);
		const bool probeOver = g_probing && now - g_probeTick >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_PROBE_MS);
		if(!judged || g_frameEmaS <= CTR_ADAPTIVE_SLOW_FRAME_S) {
			g_slowSince = 0;
		} else if(g_slowSince == 0) {
			g_slowSince = now;
		}
		if(g_slowSince != 0 && (probeOver || now - g_slowSince >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_SLOW_MS))) {
			const unsigned int fps = ctrFpsTenths(g_frameEmaS);
			if(g_probing) {
				g_backoffS = (g_backoffS * 2u < CTR_ADAPTIVE_BACKOFF_MAX_S) ? g_backoffS * 2u : CTR_ADAPTIVE_BACKOFF_MAX_S;
				g_probesFailed++;
				ctrDebugLog("arx: adaptive stereo: probe failed (fps %u.%u), pause %u s", fps / 10, fps % 10, g_backoffS);
			} else {
				ctrDebugLog("arx: adaptive stereo: k -> 0 (fps %u.%u)", fps / 10, fps % 10);
			}
			ctrAdaptiveStereoOff();
		} else if(probeOver) {
			const unsigned int fps = ctrFpsTenths(g_frameEmaS);
			g_probing = false;
			g_backoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
			ctrDebugLog("arx: adaptive stereo: probe ok (fps %u.%u)", fps / 10, fps % 10);
		}
	} else if(g_stereoZeroTick != 0) {
		const u64 sinceZero = now - g_stereoZeroTick;
		/* The average has had CTR_ADAPTIVE_SETTLE_MS of mono frames: since k reached 0, and since it started anew */
		if(g_rightEyeCostPending && sinceZero >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_SETTLE_MS)
		   && now - g_adaptiveEngageTick >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_GRACE_MS + CTR_ADAPTIVE_SETTLE_MS)) {
			const unsigned int stereo = ctrFloatTenths(g_stereoEmaS * 1000.f);
			const unsigned int mono = ctrFloatTenths(g_frameEmaS * 1000.f);
			unsigned int cost;
			g_rightEyeCostS = (g_stereoEmaS > g_frameEmaS) ? g_stereoEmaS - g_frameEmaS : 0.f;
			g_rightEyeCostKnown = true;
			g_rightEyeCostPending = false;
			cost = ctrFloatTenths(g_rightEyeCostS * 1000.f);
			ctrDebugLog("arx: adaptive stereo: right eye cost %u.%u ms (stereo %u.%u ms, mono %u.%u ms)", cost / 10,
			            cost % 10, stereo / 10, stereo % 10, mono / 10, mono % 10);
		}
		if(g_frameEmaS > CTR_ADAPTIVE_FAST_FRAME_S) {
			g_fastSince = 0;
		} else if(g_fastSince == 0) {
			g_fastSince = now;
		}
		/* Not while the adaptive quality gives something up: it comes back first */
		if(g_fastSince != 0 && now - g_fastSince >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_HOLD_MS)
		   && sinceZero >= CTR_MS_TO_TICKS(g_backoffS * 1000u) && ctrQualityAtFull()) {
			g_stereoOn = true;
			g_probing = true;
			g_probeTick = now;
			g_slowSince = 0;
			g_fastSince = 0;
			g_probes++;
			ctrDebugLog("arx: adaptive stereo: probe (pause %u s)", g_backoffS);
		} else if(g_backoffS != CTR_ADAPTIVE_BACKOFF_MIN_S
		          && sinceZero >= CTR_MS_TO_TICKS(g_backoffS * 1000u + CTR_ADAPTIVE_BACKOFF_RESET_MS)) {
			/* The backoff long over and still no probe: the mono frame rate holds them back, the failures are old */
			g_backoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
			ctrDebugLog("arx: adaptive stereo: backoff reset (60 s)");
		}
	}
}

/* The adaptive stereo fields of the frame summary line; the probe counts start anew */
static void ctrFormatAdaptiveStereo(char * out, size_t size) {
	const unsigned int k = (unsigned int)(g_stereoK * 100.f + .5f);
	if(!g_adaptiveEnabled) {
		snprintf(out, size, "stereo k off (config)");
	} else {
		char cost[32];
		if(g_rightEyeCostKnown) {
			const unsigned int tenths = ctrFloatTenths(g_rightEyeCostS * 1000.f);
			snprintf(cost, sizeof(cost), "%u.%u ms", tenths / 10, tenths % 10);
		} else {
			snprintf(cost, sizeof(cost), "not measured");
		}
		snprintf(out, size, "stereo k %u%%, right eye cost %s, backoff %u s, probes %u (failed %u)", k, cost, g_backoffS,
		         g_probes, g_probesFailed);
	}
	g_probes = 0;
	g_probesFailed = 0;
}

void ctrSetAdaptiveQualityEnabled(bool enabled) {
	g_qualityEnabled = enabled;
}

void ctrAdaptiveQualityReset(void) {
	g_qualityEngaged = false;
	g_depthScale = 1.f;
	g_depthTarget = 1.f;
	g_depthProbeFrom = 1.f;
	g_depthProbing = false;
	g_depthFalling = false;
	g_depthSlowSince = 0;
	g_depthFastSince = 0;
	g_depthDeepFastSince = 0;
	g_depthUpSince = 0;
	g_depthExtraSince = 0;
	g_depthProbeTick = 0;
	g_depthDownTick = 0;
	g_qualityEmaS = 0.f;
	g_depthBackoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
}

float ctrRenderDepthScale(void) {
	return g_qualityEnabled ? g_depthScale : 1.f;
}

unsigned int ctrFarAnimPeriod(void) {
	if(!g_qualityEnabled || g_depthScale >= 1.f) {
		return 1u;
	}
	return g_depthScale <= CTR_FAR_ANIM_THIRD_DEPTH ? 3u : 2u;
}

float ctrFarAnimDistance(void) {
	return CTR_FAR_ANIM_DISTANCE * (g_qualityEnabled ? g_depthScale : 1.f);
}

/* Wall flicker (owner decision 2026-10-21, decisions/0033-town-perf.md): the walls flicker with the fires again only
 * with a large surplus, s = 1 and 30 fps held for CTR_WALL_FLICKER_HOLD_MS; off at once when that ends, and then
 * not on again for CTR_WALL_FLICKER_PAUSE_MS, so that it does not come and go */
#define CTR_WALL_FLICKER_HOLD_MS 10000u
#define CTR_WALL_FLICKER_PAUSE_MS 60000u
static bool g_wallFlicker = false;
static u64 g_wallFlickerOffTick = 0;
static bool g_steadyWallEnabled = true;

void ctrSetSteadyWallLightEnabled(bool enabled) {
	g_steadyWallEnabled = enabled;
}

bool ctrSteadyWallLight(void) {
	return g_steadyWallEnabled && !ctrWallFlickerAllowed();
}

bool ctrWallFlickerAllowed(void) {
	const u64 now = svcGetSystemTick();
	/* A probe beyond 1 (s >= 1 all along) does not count against the surplus */
	const bool surplus = g_qualityEnabled && g_qualityEngaged && g_depthScale >= 1.f && g_depthTarget >= 1.f
	                     && !(g_depthProbing && g_depthProbeFrom < 1.f) && g_depthFastSince != 0
	                     && now - g_depthFastSince >= CTR_MS_TO_TICKS(CTR_WALL_FLICKER_HOLD_MS);
	if(g_wallFlicker && !surplus) {
		g_wallFlicker = false;
		g_wallFlickerOffTick = now;
	} else if(!g_wallFlicker && surplus
	          && (g_wallFlickerOffTick == 0 || now - g_wallFlickerOffTick >= CTR_MS_TO_TICKS(CTR_WALL_FLICKER_PAUSE_MS))) {
		g_wallFlicker = true;
	}
	return g_wallFlicker;
}

unsigned int ctrMiniMapDotPeriod(void) {
	if(!g_qualityEnabled || g_depthScale >= 1.f) {
		return 1u;
	}
	if(g_depthScale >= .7f) {
		return 2u;
	}
	return g_depthScale >= CTR_RENDER_DEPTH_DEEP - .001f ? 3u : 4u;
}

/* The regulator's step for the trace: 0 at s = 1, one per .1 down to CTR_RENDER_DEPTH_DEEP (5), then one per
 * CTR_QUALITY_DEEP_STEP (9 at CTR_RENDER_DEPTH_MIN) */
static unsigned int ctrQualityStep(void) {
	if(g_depthScale >= 1.f) {
		return 0u;
	}
	if(g_depthScale >= CTR_RENDER_DEPTH_DEEP - .001f) {
		return (unsigned int)((1.f - g_depthScale) / CTR_QUALITY_STEP + .5f);
	}
	return 5u + (unsigned int)((CTR_RENDER_DEPTH_DEEP - g_depthScale) / CTR_QUALITY_DEEP_STEP + .5f);
}

unsigned int ctrAdaptiveQualityStep(void) {
	return ctrQualityStep();
}

/* The particle cap for s: all of them at 1, CTR_PARTICLE_CAP_MIN at CTR_RENDER_DEPTH_DEEP, linear between; on the
 * deep steps further down to CTR_PARTICLE_CAP_DEEP_MIN at CTR_RENDER_DEPTH_MIN (owner decision 20.10: 600, 525, 450,
 * 375, 300) */
static unsigned int ctrParticleCapFor(unsigned int most) {
	float relief;
	if(!g_qualityEnabled || g_depthScale >= 1.f) {
		return most;
	}
	if(g_depthScale < CTR_RENDER_DEPTH_DEEP) {
		const float deep = (CTR_RENDER_DEPTH_DEEP - g_depthScale) / (CTR_RENDER_DEPTH_DEEP - CTR_RENDER_DEPTH_MIN);
		const unsigned int cap = CTR_PARTICLE_CAP_MIN
		                         - (unsigned int)((float)(CTR_PARTICLE_CAP_MIN - CTR_PARTICLE_CAP_DEEP_MIN)
		                                          * (deep < 1.f ? deep : 1.f) + .5f);
		return most < cap ? most : cap;
	}
	if(most <= CTR_PARTICLE_CAP_MIN) {
		return most;
	}
	relief = (1.f - g_depthScale) / (1.f - CTR_RENDER_DEPTH_DEEP);
	if(relief > 1.f) {
		relief = 1.f;
	}
	return most - (unsigned int)((float)(most - CTR_PARTICLE_CAP_MIN) * relief + .5f);
}

unsigned int ctrParticleCap(unsigned int most) {
	g_particleCapMost = most;
	return ctrParticleCapFor(most);
}

void ctrNoteParticleRefused(void) {
	g_particlesRefused++;
}

void ctrNoteFarAnimSkipped(unsigned int entities) {
	g_farAnimSkipped += entities;
	g_farAnimPasses++;
}

static unsigned int ctrPercent(float factor) {
	return (unsigned int)(factor * 100.f + .5f);
}

/* s has stopped going down (the slow rule no longer holds, or the lowest s is reached) */
static void ctrQualityFallEnd(void) {
	if(g_depthFalling) {
		const unsigned int fps = ctrFpsTenths(g_qualityEmaS);
		g_depthFalling = false;
		ctrDebugLog("arx: render depth: -> %u%% (fps %u.%u)", ctrPercent(g_depthScale), fps / 10, fps % 10);
	}
}

/* Beyond the usual depth only while the stereo has nothing to win back: no right eye wanted (slider at 0, adaptive
 * stereo off) or the right eye fully on */
static bool ctrQualityExtraAllowed(void) {
	return !g_adaptiveEngaged || g_stereoK >= 1.f;
}

/* Called by ctrBeginFrame after the adaptive stereo, with the effective 3D depth of the frame: moves s for the frame
 * being announced */
static void ctrAdaptiveQualityUpdate(void) {
	const u64 now = svcGetSystemTick();
	const u64 interval = g_qualityPrevTick != 0 ? now - g_qualityPrevTick : 0;
	float dtS, stepS;
	bool stereoMoving, rightEye, mayLower, lowering = false;
	g_qualityPrevTick = now;
	if(!g_qualityEnabled || !g_adaptiveActive) {
		g_qualityEngaged = false;
		ctrQualityFallEnd();
		return;
	}
	if(!g_qualityEngaged) {
		/* A level drawn again: the average starts anew once the grace is over, a probe under way is judged anew */
		g_qualityEngaged = true;
		g_qualityEngageTick = now;
		g_qualityEmaS = 0.f;
		g_depthSlowSince = 0;
		g_depthFastSince = 0;
		g_depthDeepFastSince = 0;
		g_depthUpSince = 0;
		g_depthExtraSince = 0;
		if(g_depthProbing) {
			g_depthProbeTick = now;
		}
		return;
	}
	dtS = (float)interval / (float)SYSCLOCK_ARM11;
	stepS = dtS < CTR_ADAPTIVE_RAMP_MAX_STEP_S ? dtS : CTR_ADAPTIVE_RAMP_MAX_STEP_S;
	/* The stereo first (below): while k fades or a stereo probe runs, s does not move at all, not even to finish its
	 * own fade, so that k and s never change in the same frame */
	stereoMoving = g_adaptiveEngaged && (g_probing || (g_stereoOn ? g_stereoK < 1.f : g_stereoK > 0.f));
	/* Fade a probe's step in, or back out; the depth beyond 1 fades out even while the stereo moves (it is given up
	 * first) */
	if(stereoMoving && !(g_depthScale > 1.f && g_depthScale > g_depthTarget)) {
		/* held */
	} else if(g_depthScale < g_depthTarget) {
		g_depthScale += stepS * (CTR_QUALITY_STEP / CTR_QUALITY_STEP_RAMP_S);
		g_depthScale = g_depthScale < g_depthTarget ? g_depthScale : g_depthTarget;
	} else if(g_depthScale > g_depthTarget) {
		g_depthScale -= stepS * (CTR_QUALITY_STEP / CTR_QUALITY_STEP_RAMP_S);
		g_depthScale = g_depthScale > g_depthTarget ? g_depthScale : g_depthTarget;
	}
	if(now - g_qualityEngageTick < CTR_MS_TO_TICKS(CTR_ADAPTIVE_GRACE_MS)) {
		return;
	}
	if(interval > CTR_MS_TO_TICKS(CTR_ADAPTIVE_MAX_INTERVAL_MS)) {
		g_depthSlowSince = 0;
		g_depthFastSince = 0;
		g_depthDeepFastSince = 0;
		g_depthUpSince = 0;
		g_depthExtraSince = 0;
		ctrQualityFallEnd();
		return;
	}
	g_qualityEmaS = ctrFrameEma(g_qualityEmaS, dtS);
	/* The stereo first: s stands still while k fades or a stereo probe runs, and goes down only without a right eye
	 * (k at 0, the slider at 0) or with the stereo the player fixed (adaptive stereo off) */
	rightEye = g_targetRight && g_sliderEff > 0.f;
	mayLower = !rightEye || !g_adaptiveEnabled;
	if(stereoMoving) {
		if(g_depthScale > 1.f && g_qualityEmaS > CTR_QUALITY_EXTRA_SLOW_FRAME_S && g_depthTarget > 1.f) {
			/* The stereo gives way: the depth beyond 1 goes at once */
			g_depthTarget = 1.f;
			g_depthProbing = false;
			g_depthDownTick = now;
			ctrDebugLog("arx: render depth: -> 100%% (stereo gives way)");
		}
		g_depthSlowSince = 0;
		g_depthFastSince = 0;
		g_depthDeepFastSince = 0;
		g_depthUpSince = 0;
		g_depthExtraSince = 0;
		if(g_depthProbing) {
			g_depthProbeTick = now;
		}
		ctrQualityFallEnd();
		return;
	}
	if(g_qualityEmaS > CTR_ADAPTIVE_FAST_FRAME_S) {
		g_depthFastSince = 0;
	} else if(g_depthFastSince == 0) {
		g_depthFastSince = now;
	}
	/* The deep steps come back from 22 fps (CTR_QUALITY_SLOW_FRAME_S), the others from 26 fps, beyond 1 from 40 */
	if(g_qualityEmaS > CTR_QUALITY_SLOW_FRAME_S) {
		g_depthDeepFastSince = 0;
	} else if(g_depthDeepFastSince == 0) {
		g_depthDeepFastSince = now;
	}
	if(g_qualityEmaS > CTR_QUALITY_UP_FRAME_S) {
		g_depthUpSince = 0;
	} else if(g_depthUpSince == 0) {
		g_depthUpSince = now;
	}
	if(g_qualityEmaS > CTR_QUALITY_EXTRA_FRAME_S) {
		g_depthExtraSince = 0;
	} else if(g_depthExtraSince == 0) {
		g_depthExtraSince = now;
	}
	if(g_depthProbing) {
		/* Judged once the step is in, decided at the end at the latest */
		const bool judged = now - g_depthProbeTick >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_PROBE_SKIP_MS);
		const bool probeOver = now - g_depthProbeTick >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_PROBE_MS);
		const unsigned int fps = ctrFpsTenths(g_qualityEmaS);
		/* A probe from a deep step fails only where the deep steps go down, one beyond 1 below 30 fps */
		const float slowFrameS = g_depthProbeFrom < CTR_RENDER_DEPTH_DEEP - .001f ? CTR_QUALITY_VERY_SLOW_FRAME_S
		                         : g_depthProbeFrom >= 1.f ? CTR_QUALITY_EXTRA_SLOW_FRAME_S
		                         : CTR_QUALITY_SLOW_FRAME_S;
		if(!judged || g_qualityEmaS <= slowFrameS) {
			g_depthSlowSince = 0;
		} else if(g_depthSlowSince == 0) {
			g_depthSlowSince = now;
		}
		if(g_depthSlowSince != 0 && (probeOver || now - g_depthSlowSince >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_SLOW_MS))) {
			g_depthBackoffS = (g_depthBackoffS * 2u < CTR_ADAPTIVE_BACKOFF_MAX_S) ? g_depthBackoffS * 2u
			                                                                       : CTR_ADAPTIVE_BACKOFF_MAX_S;
			g_depthTarget = g_depthProbeFrom;
			g_depthProbing = false;
			g_depthDownTick = now;
			g_depthSlowSince = 0;
			g_depthFastSince = 0;
			g_depthDeepFastSince = 0;
			g_depthUpSince = 0;
			g_depthExtraSince = 0;
			g_depthProbesFailed++;
			ctrDebugLog("arx: render depth: -> %u%% (fps %u.%u, probe failed, pause %u s)", ctrPercent(g_depthTarget),
			            fps / 10, fps % 10, g_depthBackoffS);
		} else if(probeOver) {
			g_depthProbing = false;
			ctrDebugLog("arx: render depth: -> %u%% (fps %u.%u, probe ok)", ctrPercent(g_depthTarget), fps / 10,
			            fps % 10);
		}
		return;
	}
	/* Down: below 22 fps for a second, then as long as it lasts; at CTR_RENDER_DEPTH_DEEP and below, only below
	 * 15 fps, at half the rate */
	const bool deep = g_depthScale <= CTR_RENDER_DEPTH_DEEP + .001f;
	const bool extra = g_depthScale > 1.f + .001f;
	const float slowFrameS = extra ? CTR_QUALITY_EXTRA_SLOW_FRAME_S
	                         : deep ? CTR_QUALITY_VERY_SLOW_FRAME_S : CTR_QUALITY_SLOW_FRAME_S;
	/* Beyond 1 the depth gives way whatever the stereo does: it is a bonus */
	if((!mayLower && !extra) || g_qualityEmaS <= slowFrameS) {
		g_depthSlowSince = 0;
	} else if(g_depthSlowSince == 0) {
		g_depthSlowSince = now;
	}
	if(g_depthSlowSince != 0 && now - g_depthSlowSince >= CTR_MS_TO_TICKS(CTR_ADAPTIVE_SLOW_MS)
	   && g_depthScale > CTR_RENDER_DEPTH_MIN) {
		/* Not past the deep threshold in one go: there s stops, and goes on only once the very slow rule has held for
		 * a second of its own */
		const float floorS = extra ? 1.f : deep ? CTR_RENDER_DEPTH_MIN : CTR_RENDER_DEPTH_DEEP;
		lowering = true;
		g_depthScale -= stepS * (deep ? CTR_QUALITY_DOWN_PER_S * .5f : CTR_QUALITY_DOWN_PER_S);
		g_depthScale = g_depthScale > floorS ? g_depthScale : floorS;
		if(extra && g_depthScale <= 1.f + .001f) {
			/* Back at the usual depth: below it only by the rule for 22 fps, with a second of its own; the next try
			 * beyond 1 waits twice as long, so that the bonus does not come and go */
			g_depthBackoffS = (g_depthBackoffS * 2u < CTR_ADAPTIVE_BACKOFF_MAX_S) ? g_depthBackoffS * 2u
			                                                                       : CTR_ADAPTIVE_BACKOFF_MAX_S;
			g_depthScale = 1.f;
			g_depthTarget = 1.f;
			g_depthSlowSince = 0;
			lowering = false;
		}
		if(!deep && g_depthScale <= CTR_RENDER_DEPTH_DEEP + .001f) {
			g_depthScale = CTR_RENDER_DEPTH_DEEP;
			g_depthTarget = g_depthScale;
			g_depthSlowSince = 0;
			lowering = false; /* the fall ends here (traced below) */
		}
		g_depthTarget = g_depthScale;
		g_depthDownTick = now;
		g_depthFalling = true;
	}
	if(!lowering || g_depthScale <= CTR_RENDER_DEPTH_MIN) {
		ctrQualityFallEnd();
	}
	if(lowering) {
		return;
	}
	/* Up: a probe once 26 fps (22 fps from a deep step, 40 fps beyond 1) have held and the backoff is over since s
	 * last went down */
	const bool deepProbe = g_depthScale < CTR_RENDER_DEPTH_DEEP - .001f;
	const bool extraProbe = g_depthScale >= 1.f;
	const u64 upSince = deepProbe ? g_depthDeepFastSince : extraProbe ? g_depthExtraSince : g_depthUpSince;
	const unsigned int holdMs = extraProbe ? CTR_QUALITY_EXTRA_HOLD_MS : CTR_QUALITY_UP_HOLD_MS;
	if(g_depthScale < CTR_RENDER_DEPTH_MAX - .001f && g_depthScale == g_depthTarget && upSince != 0
	   && now - upSince >= CTR_MS_TO_TICKS(holdMs) && (!extraProbe || ctrQualityExtraAllowed())
	   && (g_depthDownTick == 0 || now - g_depthDownTick >= CTR_MS_TO_TICKS(g_depthBackoffS * 1000u))) {
		g_depthProbeFrom = g_depthScale;
		g_depthTarget = g_depthScale + (deepProbe ? CTR_QUALITY_DEEP_STEP : CTR_QUALITY_STEP);
		if(deepProbe && g_depthTarget > CTR_RENDER_DEPTH_DEEP - CTR_QUALITY_DEEP_STEP * .5f) {
			g_depthTarget = CTR_RENDER_DEPTH_DEEP;
		}
		if(!extraProbe && g_depthTarget > 1.f - CTR_QUALITY_STEP * .5f) {
			g_depthTarget = 1.f;
		}
		if(g_depthTarget > CTR_RENDER_DEPTH_MAX - CTR_QUALITY_STEP * .5f) {
			g_depthTarget = CTR_RENDER_DEPTH_MAX;
		}
		g_depthProbing = true;
		g_depthProbeTick = now;
		g_depthSlowSince = 0;
		g_depthProbes++;
		ctrDebugLog("arx: render depth: probe to %u%% (pause %u s)", ctrPercent(g_depthTarget), g_depthBackoffS);
	} else if(g_depthBackoffS != CTR_ADAPTIVE_BACKOFF_MIN_S && g_depthUpSince != 0
	          && now - g_depthUpSince >= CTR_MS_TO_TICKS(CTR_QUALITY_STABLE_RESET_MS)
	          && (g_depthDownTick == 0
	              || now - g_depthDownTick >= CTR_MS_TO_TICKS(g_depthBackoffS * 1000u + CTR_QUALITY_STABLE_RESET_MS))) {
		/* (counted from the end of the pause: a probe that fails at once keeps doubling it) */
		/* 26 fps steady for a long while: the failures are old, the next probe soon */
		g_depthBackoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
		ctrDebugLog("arx: render depth: backoff reset (stable)");
	} else if(g_depthBackoffS != CTR_ADAPTIVE_BACKOFF_MIN_S && g_depthDownTick != 0
	          && now - g_depthDownTick >= CTR_MS_TO_TICKS(g_depthBackoffS * 1000u + CTR_ADAPTIVE_BACKOFF_RESET_MS)) {
		/* The backoff long over without s lowered again: the failures are old */
		g_depthBackoffS = CTR_ADAPTIVE_BACKOFF_MIN_S;
		ctrDebugLog("arx: render depth: backoff reset (60 s)");
	}
}

/* Why s is where it is, for the trace (owner's report 2026-10-21: the depth did not come back, the trace did not say
 * why) */
static void ctrQualityHoldReason(char * out, size_t size) {
	const u64 now = svcGetSystemTick();
	const unsigned int fps = ctrFpsTenths(g_qualityEmaS);
	const bool deepStep = g_depthScale < CTR_RENDER_DEPTH_DEEP - .001f;
	const bool atFullOrBeyond = g_depthScale >= 1.f;
	const float upFrameS = deepStep ? CTR_QUALITY_SLOW_FRAME_S
	                       : atFullOrBeyond ? CTR_QUALITY_EXTRA_FRAME_S : CTR_QUALITY_UP_FRAME_S;
	const unsigned int upFps = (unsigned int)(1.f / upFrameS + .5f);
	const u64 backoffEnd = g_depthDownTick + CTR_MS_TO_TICKS(g_depthBackoffS * 1000u);
	const bool stereoMoving = g_adaptiveEngaged && (g_probing || (g_stereoOn ? g_stereoK < 1.f : g_stereoK > 0.f));
	if(!g_qualityEngaged) {
		snprintf(out, size, "idle");
	} else if(g_qualityEmaS <= 0.f) {
		snprintf(out, size, "measuring");
	} else if(stereoMoving) {
		snprintf(out, size, "hold: stereo moving");
	} else if(g_depthScale != g_depthTarget && !g_depthProbing) {
		snprintf(out, size, "fading to %u%%", ctrPercent(g_depthTarget));
	} else if(g_depthProbing) {
		snprintf(out, size, "probe to %u%%", ctrPercent(g_depthTarget));
	} else if(g_depthFalling) {
		snprintf(out, size, "falling (fps %u.%u)", fps / 10, fps % 10);
	} else if(g_depthScale >= CTR_RENDER_DEPTH_MAX - .001f) {
		snprintf(out, size, "max");
	} else if(atFullOrBeyond && !ctrQualityExtraAllowed()) {
		snprintf(out, size, "full (stereo first)");
	} else if(g_qualityEmaS > upFrameS) {
		snprintf(out, size, "hold: fps %u.%u < %u", fps / 10, fps % 10, upFps);
	} else if(g_depthDownTick != 0 && now < backoffEnd) {
		snprintf(out, size, "hold: backoff %u s, %u s left", g_depthBackoffS,
		         (unsigned int)((backoffEnd - now) / SYSCLOCK_ARM11) + 1u);
	} else {
		snprintf(out, size, "hold: fps %u.%u steady for the next step", fps / 10, fps % 10);
	}
}

/* The line after the frame summary: the regulator's step and what it gives up beyond the render depth (the summary
 * line itself is near the size of the log buffer) */
static void ctrQualityStepLine(void) {
	if(g_qualityEnabled) {
		char cap[16];
		if(g_particleCapMost != 0) {
			snprintf(cap, sizeof(cap), "%u", ctrParticleCapFor(g_particleCapMost));
		} else {
			snprintf(cap, sizeof(cap), "n/a");
		}
		/* Beyond the far distance under load also: half the fire particles, the flare raycasts at the far anim
		 * rate, no blob shadows (ParticleEffects.cpp, LightFlare.cpp, BlobShadow.cpp; counts in the phases lines) */
		char reason[64];
		ctrQualityHoldReason(reason, sizeof(reason));
		ctrDebugLog("arx: quality step %u (%s): render depth %u%%, far anim every %u frames beyond %u, map dots every %u "
		            "frames, particles cap %s, far fires/flares/shadows %s, walls %s",
		            ctrQualityStep(), reason, ctrPercent(g_depthScale), ctrFarAnimPeriod(),
		            (unsigned int)(ctrFarAnimDistance() + .5f), ctrMiniMapDotPeriod(), cap,
		            ctrFarAnimPeriod() > 1 ? "reduced" : "full",
		            !g_steadyWallEnabled ? "flicker (config)" : g_wallFlicker ? "flicker" : "steady");
	}
}

/* The adaptive quality fields of the frame summary line; the counts start anew */
static void ctrFormatAdaptiveQuality(char * out, size_t size) {
	if(!g_qualityEnabled) {
		snprintf(out, size, "adaptive quality off (config)");
	} else {
		const unsigned int skipped = g_farAnimPasses ? (g_farAnimSkipped * 10u + g_farAnimPasses / 2u) / g_farAnimPasses
		                                             : 0u;
		char cap[16];
		if(g_particleCapMost != 0) {
			snprintf(cap, sizeof(cap), "%u", ctrParticleCapFor(g_particleCapMost));
		} else {
			snprintf(cap, sizeof(cap), "n/a"); /* no particle asked for yet */
		}
		snprintf(out, size, "render depth %u%%, backoff %u s, probes %u (failed %u), particles cap %s (refused %u), "
		         "far anim skipped %u.%u/frame", ctrPercent(g_depthScale), g_depthBackoffS, g_depthProbes,
		         g_depthProbesFailed, cap, g_particlesRefused, skipped / 10, skipped % 10);
	}
	g_depthProbes = 0;
	g_depthProbesFailed = 0;
	g_particlesRefused = 0;
	g_farAnimSkipped = 0;
	g_farAnimPasses = 0;
}

void ctrBeginFrame(void) {
	if(g_inFrame || g_exitRequested) {
		return;
	}
	g_framePending = true;
	/* The 3D slider decides for the whole frame: at 0 the top screen is drawn once (mono or wide). Read now, not when
	 * the frame starts: the engine culls the scene (ctrStereoMaxImageShift) in its update, before the frame's first
	 * clear, and the culling margin and the eye shift must come from the same position. */
	g_slider = osGet3DSliderState();
	ctrAdaptiveStereoUpdate();
	g_sliderEff = g_adaptiveEngaged ? g_slider * g_stereoK : g_slider;
	ctrAdaptiveQualityUpdate();
	g_eyeOffset = (g_targetRight && g_sliderEff > 0.f) ? CTR_STEREO_HALF_INTERAXIAL * g_sliderEff : 0.f;
}

/*
 * The frame starts: C3D_FrameBegin has waited for the previous frame's GX queue (since waitStart, the gpu wait of the
 * summary line). Per-frame state, the top screen mode, and the clears to black of the screens (0xRRGGBBAA), only
 * asked for like every clear (ctrIssueClears): the engine clears again with its own colour.
 */
static void ctrStartFrame(u64 waitStart) {
	u64 wait;
	g_frameStartTick = svcGetSystemTick();
	wait = g_frameStartTick - waitStart;
	g_gpuWaitTicks += wait;
	ctrProfileChargeChild("gpu wait", wait);
	if(wait > g_gpuWaitTicksMax) {
		g_gpuWaitTicksMax = wait;
	}
	/* C3D_FrameBegin waited for the previous frame's GX queue: that frame's drawing time is final */
	if(g_gpuDrawPending) {
		g_gpuDrawPending = false;
		ctrNoteGpuTime(&g_gpuDraw, C3D_GetDrawingTime());
	}
	g_inFrame = true;
	if(g_vertexPoolUsed > g_vertexPoolPeak) {
		g_vertexPoolPeak = g_vertexPoolUsed; /* the pool only grows in a frame: the last frame's use */
	}
	g_vertexPoolUsed = 0;
	ctrForgetApplied();
	ctrFreeDeferred();
	g_drawCalls = 0;
	g_drawnTriangles = 0;
	memset(&g_flushCounts, 0, sizeof(g_flushCounts));
	g_drawTarget = NULL;
	g_topBatchCount = 0;
	ctrSetTopMode();
	/* Stereo exactly when ctrBeginFrame gave the eyes an offset: a right eye target and an effective depth above 0
	 * (the slider times the adaptive factor k) */
	g_stereo = g_topMode == CTR_TOP_STEREO;
	memset(g_clearPending, 0, sizeof(g_clearPending));
	memset(g_targetDrawn, 0, sizeof(g_targetDrawn));
	g_clearsRequested = 0;
	#if ARX_CPU_SELFCHECK
	g_clearsIssued = false;
	g_selfClearLate = false;
	#endif
	if(g_targets[0]) {
		ctrRequestClear(CTR_CLEAR_TOP, 0x000000FF);
	}
	if(g_stereo) {
		ctrRequestClear(CTR_CLEAR_RIGHT, 0x000000FF);
	}
	if(g_targets[1]) {
		ctrRequestClear(CTR_CLEAR_BOTTOM, 0x000000FF);
	}
}

/*
 * Start the frame announced by ctrBeginFrame, at its first clear or draw (unless ctrTryEnsureFrame has started it
 * already). Until then the CPU runs the engine's update while the GPU still draws the previous frame.
 * C3D_FrameBegin(0) waits for the previous frame's GPU queue, and with it for the request of its swap (citro3d's queue
 * callback). If the previous frame started less than one VBlank ago, C3D_FrameSync then waits for the next VBlank,
 * which presents that swap: frames faster than the screens (menus) stay at their refresh rate. Slower ones start at
 * once, rather than at the next VBlank. Both waits count as the frame's gpu wait in the summary line.
 */
static void ctrEnsureFrame(void) {
	u64 start;
	if(!g_framePending) {
		ctrTexCopyStagedBeforeDraws(); /* a frame started early: VRAM uploads queued since its start */
		return;
	}
	g_framePending = false;
	/* After an exit request the HOME menu may own the GPU: citro3d's suspend hook has stopped its VBlank counter, so
	 * C3D_FrameSync would wait forever. No frame starts, and its draws are dropped. */
	if(g_exitRequested) {
		return;
	}
	start = svcGetSystemTick();
	ctrHangScopeBegin("C3D_FrameBegin");
	C3D_FrameBegin(0);
	ctrHangScopeEnd();
	if(svcGetSystemTick() - g_frameStartTick < CTR_VBLANK_TICKS) {
		ctrHangScopeBegin("C3D_FrameSync");
		C3D_FrameSync();
		ctrHangScopeEnd();
	}
	ctrStartFrame(start);
}

/*
 * The start of ctrEnsureFrame when it would wait for nothing. C3D_FRAME_NONBLOCK: gxCmdQueueWait with timeout 0, which
 * only reads whether the queue still runs (and the system tick); while the GPU is busy C3D_FrameBegin returns false
 * and changes nothing. Less than one VBlank after the last frame start ctrEnsureFrame would wait for the next VBlank:
 * that wait is left to it, so frames faster than the screens are paced as before.
 */
bool ctrTryEnsureFrame(void) {
	u64 start;
	if(g_inFrame) {
		return true;
	}
	if(!g_framePending || g_exitRequested) {
		return false;
	}
	start = svcGetSystemTick();
	if(start - g_frameStartTick < CTR_VBLANK_TICKS) {
		return false;
	}
	#if ARX_CPU_SELFCHECK
	/* Between frames, nothing of the last one left: its batch flushed, its clears issued */
	if(g_batch.count > 0 || g_clearPending[CTR_CLEAR_TOP] || g_clearPending[CTR_CLEAR_BOTTOM]
	   || g_clearPending[CTR_CLEAR_RIGHT]) {
		ctrProfileCount("selfcheck early start state", 1);
	}
	#endif
	ctrProfileCount("frame early start tries", 1);
	if(!C3D_FrameBegin(C3D_FRAME_NONBLOCK)) {
		return false;
	}
	g_framePending = false;
	ctrStartFrame(start);
	ctrProfileCount("frame early starts", 1);
	return true;
}

/* Frame summary line in sdmc:/arx-debug.txt at most this often; the first one this long after the first frame */
#define CTR_FRAME_SUMMARY_INTERVAL_MS 10000

unsigned int ctrFrameCount(void) {
	return g_frames;
}

/* Start of the current summary interval: the previous summary line, or the first frame */
static u64 g_summaryTime = 0;
static unsigned int g_summaryFrames = 0;

/* Main thread frame phases since the last summary line (ctrNoteFrameTimes), in microseconds */
enum { CTR_PHASE_UPDATE, CTR_PHASE_RENDER, CTR_PHASE_PRESENT, CTR_PHASE_COUNT };
static u64 g_phaseSum[CTR_PHASE_COUNT];
static unsigned int g_phaseMax[CTR_PHASE_COUNT];
static unsigned int g_timedFrames = 0;

/* Sound update passes since the last summary line. Written by the sound update thread, which preempts the main
 * thread (both run on core 0), so every access is atomic. The summary takes them with one exchange each: a pass
 * that lands between those exchanges is split across two lines, which is fine for a diagnostic. */
enum { CTR_SOUND_PASS, CTR_SOUND_LOCK_WAIT, CTR_SOUND_AL, CTR_SOUND_IO, CTR_SOUND_TIME_COUNT };
static unsigned int g_soundPasses = 0;
static unsigned int g_soundUsSum[CTR_SOUND_TIME_COUNT];
static unsigned int g_soundUsMax[CTR_SOUND_TIME_COUNT];
static unsigned int g_soundSources = 0;
/* Per-frame audio updates of the main thread that found the audio lock taken (ctrNoteSoundLockBusy) */
static unsigned int g_soundLockBusy = 0;

void ctrNoteFrameTimes(unsigned int updateUs, unsigned int renderUs, unsigned int presentUs) {
	ctrHangHeartbeat();
	const unsigned int us[CTR_PHASE_COUNT] = { updateUs, renderUs, presentUs };
	int i;
	for(i = 0; i < CTR_PHASE_COUNT; i++) {
		g_phaseSum[i] += us[i];
		if(us[i] > g_phaseMax[i]) {
			g_phaseMax[i] = us[i];
		}
	}
	g_timedFrames++;
}

static void ctrAtomicMax(unsigned int * stat, unsigned int value) {
	unsigned int max = __atomic_load_n(stat, __ATOMIC_RELAXED);
	while(value > max && !__atomic_compare_exchange_n(stat, &max, value, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
	}
}

void ctrNoteSoundUpdate(unsigned int us, unsigned int lockWaitUs, unsigned int ioUs, unsigned int sources) {
	/* The rest of the pass: AL calls, with their waits for the openal device lock that the mixer holds while it mixes a
	 * buffer, and the engine's own bookkeeping */
	unsigned int alUs = (lockWaitUs + ioUs < us) ? us - lockWaitUs - ioUs : 0;
	const unsigned int times[CTR_SOUND_TIME_COUNT] = { us, lockWaitUs, alUs, ioUs };
	int i;
	__atomic_fetch_add(&g_soundPasses, 1u, __ATOMIC_RELAXED);
	for(i = 0; i < CTR_SOUND_TIME_COUNT; i++) {
		__atomic_fetch_add(&g_soundUsSum[i], times[i], __ATOMIC_RELAXED);
		ctrAtomicMax(&g_soundUsMax[i], times[i]);
	}
	__atomic_store_n(&g_soundSources, sources, __ATOMIC_RELAXED);
}

void ctrNoteSoundLockBusy(void) {
	__atomic_fetch_add(&g_soundLockBusy, 1u, __ATOMIC_RELAXED);
}

/*
 * Frame profile: self and inclusive time of the engine's ARX_PROFILE scopes (platform/profiler/Profiler.h) and the
 * ARX_PROFILE_COUNT counters, per tag, on the main thread, printed as "phases" and "counts" lines after each frame
 * summary line. Other threads (sound update, pathfinder) are not profiled: their scopes cost one check.
 *
 * Tags are static strings and are told apart by their address. A scope's self time is its inclusive time minus the
 * inclusive time of the scopes that ran inside it, which the stack collects while it is open. No heap and no
 * floating point, like the rest of the trace.
 */
#define CTR_PROFILE_SLOT_BITS 9
#define CTR_PROFILE_SLOTS (1u << CTR_PROFILE_SLOT_BITS)
/* Scopes nested deeper are not timed: their time stays in the deepest timed one */
#define CTR_PROFILE_DEPTH 48
/* Tags with the most self time printed per interval, and tags per line */
#define CTR_PROFILE_TOP 24
#define CTR_PROFILE_PER_LINE 6

typedef struct CtrProfileSlot {
	const char * tag; /* NULL: free */
	u64 selfTicks;
	u64 inclTicks;
	unsigned int calls;      /* scopes closed */
	unsigned int countCalls; /* ctrProfileCount calls */
	u64 count;               /* sum of their n */
} CtrProfileSlot;

bool g_ctrFrameProfileEnabled = true;
static CtrProfileSlot g_profileSlots[CTR_PROFILE_SLOTS];
static unsigned int g_profileSlotsUsed = 0;
/* Inclusive ticks of the scopes closed inside each open scope */
static u64 g_profileChildTicks[CTR_PROFILE_DEPTH];
static unsigned int g_profileDepth = 0;
/* Scopes closed in the interval */
static unsigned int g_profileScopes = 0;
/* The slot of the last tag: counters and loops hit the same tag many times in a row */
static const char * g_profileLastTag = NULL;
static CtrProfileSlot * g_profileLastSlot = NULL;
static bool g_profileDepthLogged = false;
static bool g_profileTableLogged = false;
/* Ticks of 1000 pairs of svcGetSystemTick back to back (what a scope reads), measured once: the overhead estimate */
static u64 g_profileTickPairs1000 = 0;
/* Per thread: 0 not known yet, 1 the main thread, 2 another one */
static __thread unsigned char t_profileThread = 0;

static void ctrProfileMeasureTicks(void) {
	const u64 start = svcGetSystemTick();
	unsigned int i;
	for(i = 0; i < 1000u; i++) {
		(void)svcGetSystemTick();
		(void)svcGetSystemTick();
	}
	g_profileTickPairs1000 = svcGetSystemTick() - start;
}

void ctrSetFrameProfileEnabled(bool enabled) {
	g_ctrFrameProfileEnabled = enabled;
	if(enabled && g_profileTickPairs1000 == 0) {
		ctrProfileMeasureTicks();
	}
}

/* Only the main thread, which libctru has no Thread object for; told once per thread */
static bool ctrProfileIsMainThread(void) {
	if(t_profileThread == 0) {
		t_profileThread = threadGetCurrent() == NULL ? 1 : 2;
	}
	return t_profileThread == 1;
}

/* The slot of a tag (open addressing on its address), NULL if the table is full */
static CtrProfileSlot * ctrProfileSlot(const char * tag) {
	unsigned int index, probes;
	if(tag == g_profileLastTag) {
		return g_profileLastSlot;
	}
	index = ((u32)(uintptr_t)tag * 2654435761u) >> (32 - CTR_PROFILE_SLOT_BITS);
	for(probes = 0; probes < CTR_PROFILE_SLOTS; probes++, index = (index + 1) & (CTR_PROFILE_SLOTS - 1)) {
		CtrProfileSlot * slot = &g_profileSlots[index];
		if(slot->tag == tag || slot->tag == NULL) {
			if(slot->tag == NULL) {
				if(g_profileSlotsUsed >= CTR_PROFILE_SLOTS * 3 / 4) {
					break;
				}
				slot->tag = tag;
				g_profileSlotsUsed++;
			}
			g_profileLastTag = tag;
			g_profileLastSlot = slot;
			return slot;
		}
	}
	if(!g_profileTableLogged) {
		g_profileTableLogged = true;
		ctrDebugLog("arx: frame profile table full (%u tags), \"%s\" and later new tags not profiled", g_profileSlotsUsed,
		            tag);
	}
	return NULL;
}

/* Open a scope, which starts at the tick read next: false if it is not profiled (another thread than the main one,
 * nesting too deep) */
static bool ctrProfileOpen(void) {
	if(!ctrProfileIsMainThread()) {
		return false;
	}
	if(g_profileDepth >= CTR_PROFILE_DEPTH) {
		if(!g_profileDepthLogged) {
			g_profileDepthLogged = true;
			ctrDebugLog("arx: frame profile scopes nested deeper than %u, the deeper ones not profiled", CTR_PROFILE_DEPTH);
		}
		return false;
	}
	g_profileChildTicks[g_profileDepth++] = 0;
	return true;
}

/* Close the scope opened last, which ran from startTicks to now */
static void ctrProfileClose(const char * tag, u64 startTicks, u64 now) {
	const u64 inclusive = now - startTicks;
	u64 children;
	CtrProfileSlot * slot;
	if(g_profileDepth == 0) {
		return;
	}
	children = g_profileChildTicks[--g_profileDepth];
	if(g_profileDepth > 0) {
		g_profileChildTicks[g_profileDepth - 1] += inclusive;
	}
	g_profileScopes++;
	slot = ctrProfileSlot(tag);
	if(slot) {
		slot->selfTicks += inclusive > children ? inclusive - children : 0;
		slot->inclTicks += inclusive;
		slot->calls++;
	}
}

unsigned long long ctrProfileScopeBegin(void) {
	return ctrProfileOpen() ? svcGetSystemTick() : 0;
}

void ctrProfileScopeEnd(const char * tag, unsigned long long startTicks) {
	ctrProfileClose(tag, startTicks, svcGetSystemTick());
}

unsigned long long ctrSubmitBegin(bool * profiled) {
	*profiled = g_ctrFrameProfileEnabled && ctrProfileOpen();
	return svcGetSystemTick();
}

void ctrSubmitEnd(const char * tag, unsigned long long startTicks, bool profiled) {
	const u64 now = svcGetSystemTick();
	g_submitTicks += now - startTicks;
	if(profiled) {
		ctrProfileClose(tag, startTicks, now);
	}
}

void ctrProfileCount(const char * tag, unsigned int n) {
	CtrProfileSlot * slot;
	if(!g_ctrFrameProfileEnabled || !ctrProfileIsMainThread()) {
		return;
	}
	slot = ctrProfileSlot(tag);
	if(slot) {
		slot->count += n;
		slot->countCalls++;
	}
}

/* Charge time spent inside the open scopes to a tag of its own, as if a scope had run there: the trace's own writes
 * and the renderer's GPU waits, batch flushes and right eye replay, so that the engine scopes around them keep only
 * their own work */
static void ctrProfileChargeChild(const char * tag, u64 ticks) {
	CtrProfileSlot * slot;
	if(!g_ctrFrameProfileEnabled || !ctrProfileIsMainThread()) {
		return;
	}
	if(g_profileDepth > 0) {
		g_profileChildTicks[g_profileDepth - 1] += ticks;
	}
	slot = ctrProfileSlot(tag);
	if(slot) {
		slot->selfTicks += ticks;
		slot->inclTicks += ticks;
		slot->calls++;
	}
}

/* Keep the tags, clear their statistics; the open scopes go on */
static void ctrProfileReset(void) {
	unsigned int i;
	for(i = 0; i < CTR_PROFILE_SLOTS; i++) {
		CtrProfileSlot * slot = &g_profileSlots[i];
		slot->selfTicks = 0;
		slot->inclTicks = 0;
		slot->calls = 0;
		slot->countCalls = 0;
		slot->count = 0;
	}
	g_profileScopes = 0;
}

/* Ticks per frame to tenths of milliseconds, and a number per frame to tenths, rounded */
static unsigned int ctrTicksTenthsMsPerFrame(u64 ticks, unsigned int frames) {
	const u64 divisor = (u64)frames * SYSCLOCK_ARM11;
	return (unsigned int)((ticks * 10000u + divisor / 2) / divisor);
}

static unsigned int ctrTenthsPerFrame(u64 value, unsigned int frames) {
	return (unsigned int)((value * 10u + frames / 2) / frames);
}

/* A tag as printed: the quotes of a stringified string literal (ARX_PROFILE("Entity preprocessing")) are left out */
static int ctrProfileTagLength(const char ** tag) {
	const char * t = *tag;
	size_t length = strlen(t);
	if(length >= 2 && t[0] == '"' && t[length - 1] == '"') {
		*tag = t + 1;
		length -= 2;
	}
	return length > 64 ? 64 : (int)length;
}

/* Append to a line buffer, never past its end */
static void ctrAppend(char * line, size_t size, size_t * used, const char * format, ...)
	__attribute__((format(printf, 4, 5)));
static void ctrAppend(char * line, size_t size, size_t * used, const char * format, ...) {
	va_list args;
	int length;
	if(*used >= size) {
		return;
	}
	va_start(args, format);
	length = vsnprintf(line + *used, size - *used, format, args);
	va_end(args);
	if(length > 0) {
		*used += (size_t)length;
		if(*used >= size) {
			*used = size - 1;
		}
	}
}

/* The "phases" lines (the tags with the most self time) and the "counts" lines of the interval */
static void ctrProfileSummary(unsigned int frames) {
	const CtrProfileSlot * top[CTR_PROFILE_TOP];
	unsigned int topCount = 0, i, j, printed;
	u64 selfTotal = 0;
	char line[900];
	size_t used;
	if(!g_ctrFrameProfileEnabled || frames == 0) {
		return;
	}
	if(g_profileTickPairs1000 == 0) {
		ctrProfileMeasureTicks(); /* on by default, without ctrSetFrameProfileEnabled */
	}
	for(i = 0; i < CTR_PROFILE_SLOTS; i++) {
		const CtrProfileSlot * slot = &g_profileSlots[i];
		if(slot->tag == NULL || slot->calls == 0) {
			continue;
		}
		selfTotal += slot->selfTicks;
		/* Insertion into the list sorted by self time, longest first */
		if(topCount < CTR_PROFILE_TOP) {
			topCount++;
		} else if(slot->selfTicks <= top[CTR_PROFILE_TOP - 1]->selfTicks) {
			continue;
		}
		for(j = topCount - 1; j > 0 && top[j - 1]->selfTicks < slot->selfTicks; j--) {
			top[j] = top[j - 1];
		}
		top[j] = slot;
	}
	for(i = 0; i < topCount; i += CTR_PROFILE_PER_LINE) {
		used = 0;
		if(i == 0) {
			const unsigned int selfTenths = ctrTicksTenthsMsPerFrame(selfTotal, frames);
			/* The two system ticks of each scope; the rest of its cost (two calls, the slot) is not counted */
			const unsigned int overheadTenths =
				ctrTicksTenthsMsPerFrame(((u64)g_profileScopes * g_profileTickPairs1000 + 500u) / 1000u, frames);
			ctrAppend(line, sizeof(line), &used,
			          "arx: phases (%u frames, scopes/frame %u, overhead ~%u.%u ms, self total %u.%u ms/frame): ", frames,
			          (g_profileScopes + frames / 2) / frames, overheadTenths / 10, overheadTenths % 10, selfTenths / 10,
			          selfTenths % 10);
		} else {
			ctrAppend(line, sizeof(line), &used, "arx: phases %u-%u: ", i + 1,
			          i + CTR_PROFILE_PER_LINE < topCount ? i + CTR_PROFILE_PER_LINE : topCount);
		}
		for(j = i; j < topCount && j < i + CTR_PROFILE_PER_LINE; j++) {
			const char * tag = top[j]->tag;
			const int length = ctrProfileTagLength(&tag);
			const unsigned int self = ctrTicksTenthsMsPerFrame(top[j]->selfTicks, frames);
			const unsigned int incl = ctrTicksTenthsMsPerFrame(top[j]->inclTicks, frames);
			const unsigned int calls = ctrTenthsPerFrame(top[j]->calls, frames);
			ctrAppend(line, sizeof(line), &used, "%s%.*s self %u.%u incl %u.%u calls %u.%u", j == i ? "" : "; ", length, tag,
			          self / 10, self % 10, incl / 10, incl % 10, calls / 10, calls % 10);
		}
		ctrDebugLog("%s", line);
	}
	printed = 0;
	used = 0;
	for(i = 0; i < CTR_PROFILE_SLOTS; i++) {
		const CtrProfileSlot * slot = &g_profileSlots[i];
		const char * tag = slot->tag;
		int length;
		unsigned int calls;
		if(tag == NULL || slot->countCalls == 0) {
			continue;
		}
		if(printed % CTR_PROFILE_PER_LINE == 0) {
			if(printed > 0) {
				ctrDebugLog("%s", line);
			}
			used = 0;
			ctrAppend(line, sizeof(line), &used, "arx: counts: ");
		}
		length = ctrProfileTagLength(&tag);
		calls = ctrTenthsPerFrame(slot->countCalls, frames);
		ctrAppend(line, sizeof(line), &used, "%s%.*s %u/frame in %u.%u calls", printed % CTR_PROFILE_PER_LINE ? "; " : "",
		          length, tag, (unsigned int)((slot->count + frames / 2) / frames), calls / 10, calls % 10);
		printed++;
	}
	if(printed > 0) {
		ctrDebugLog("%s", line);
	}
}

/* Microseconds to whole milliseconds, rounded */
static unsigned int ctrMs(u64 us) {
	return (unsigned int)((us + 500u) / 1000u);
}

/* Microseconds to tenths of milliseconds, rounded */
static unsigned int ctrTenthsMs(u64 us) {
	return (unsigned int)((us + 50u) / 100u);
}

/* Average of a phase over the timed frames of the interval, in ms */
static unsigned int ctrPhaseAvgMs(int phase) {
	return g_timedFrames ? ctrMs(g_phaseSum[phase] / g_timedFrames) : 0;
}

/* Start a new interval for the per-interval counters */
static void ctrResetIntervalCounters(void) {
	int i;
	g_texUploads = 0;
	g_texUploadTexels = 0;
	g_gpuWaitTicks = 0;
	g_gpuWaitTicksMax = 0;
	g_submitTicks = 0;
	g_submitNestedTicks = 0;
	g_flushTicks = 0;
	g_rightEyeTicks = 0;
	g_swapWaitFrames = 0;
	memset(&g_gpuDraw, 0, sizeof(g_gpuDraw));
	memset(&g_c3dCpu, 0, sizeof(g_c3dCpu));
	for(i = 0; i < CTR_PHASE_COUNT; i++) {
		g_phaseSum[i] = 0;
		g_phaseMax[i] = 0;
	}
	g_timedFrames = 0;
	ctrProfileReset();
}

/* The sound update counters of the interval that ends now; the next interval starts from zero */
typedef struct CtrSoundCounters {
	unsigned int passes;
	unsigned int usSum[CTR_SOUND_TIME_COUNT];
	unsigned int usMax[CTR_SOUND_TIME_COUNT];
	unsigned int lockBusy;
} CtrSoundCounters;

static void ctrTakeSoundCounters(CtrSoundCounters * counters) {
	int i;
	counters->passes = __atomic_exchange_n(&g_soundPasses, 0u, __ATOMIC_RELAXED);
	for(i = 0; i < CTR_SOUND_TIME_COUNT; i++) {
		counters->usSum[i] = __atomic_exchange_n(&g_soundUsSum[i], 0u, __ATOMIC_RELAXED);
		counters->usMax[i] = __atomic_exchange_n(&g_soundUsMax[i], 0u, __ATOMIC_RELAXED);
	}
	counters->lockBusy = __atomic_exchange_n(&g_soundLockBusy, 0u, __ATOMIC_RELAXED);
}

/* Average ms of one part of the sound update passes */
static unsigned int ctrSoundAvgMs(const CtrSoundCounters * counters, int part) {
	return counters->passes ? ctrMs(counters->usSum[part] / counters->passes) : 0;
}

/* The openal-soft-ctr mixer part of the summary line (empty without OpenAL); takes its statistics, which starts
 * the library's next interval as well */
static void ctrFormatMixStats(char * out, size_t size) {
	#if ARX_HAVE_OPENAL
	ALCctrMixStats mix;
	unsigned int avgTenths, maxTenths, bufferTenths, busy, playingAvg;
	if(!alcCtrTakeMixStats) {
		snprintf(out, size, ", mixer stats n/a");
		return;
	}
	alcCtrTakeMixStats(&mix);
	if(mix.core < 0) {
		snprintf(out, size, ", mixer off");
		return;
	}
	avgTenths = mix.mixes ? ctrTenthsMs(mix.mixUsTotal / mix.mixes) : 0;
	maxTenths = ctrTenthsMs(mix.mixUsMax);
	bufferTenths = ctrTenthsMs(mix.bufferUs);
	busy = mix.intervalUs ? (unsigned int)(((u64)mix.mixUsTotal * 100u + mix.intervalUs / 2) / mix.intervalUs) : 0;
	playingAvg = mix.mixes ? (mix.sourcesTotal + mix.mixes / 2) / mix.mixes : 0;
	snprintf(out, size, ", mix %u x avg %u.%u max %u.%u ms per %u.%u ms buffer, mixer core %d busy %u%%, "
	         "playing avg %u max %u, fx slots %u, dsp starved %u",
	         mix.mixes, avgTenths / 10, avgTenths % 10, maxTenths / 10, maxTenths % 10, bufferTenths / 10,
	         bufferTenths % 10, (int)mix.core, busy, playingAvg, mix.sourcesMax, mix.slotsMax, mix.starved);
	#else
	if(size > 0) {
		out[0] = '\0';
	}
	#endif
}

/* The memory line after the frame summary line (linear memory: textures, vertex buffers, the vertex pool, the command
 * buffer), then a new interval */
static void ctrMemorySummary(void) {
	size_t queued = 0;
	const CtrGpuTexture * t;
	unsigned int heapUsed, linearFree;
	char formats[200];
	for(t = g_texUploadQueue; t; t = t->nextUpload) {
		queued += t->bytes - t->stagedDone;
	}
	ctrMemoryKiB(&heapUsed, &linearFree);
	ctrLinearSample();
	if(g_vertexPoolUsed > g_vertexPoolPeak) {
		g_vertexPoolPeak = g_vertexPoolUsed; /* the frame in progress, if any */
	}
	ctrTexFormatSummary(formats, sizeof(formats));
	ctrDebugLog("arx: memory: linear free %u KiB (lowest %u), vb linear %u KiB (most %u), waiting for the gpu %u KiB, "
	            "textures %u (linear %u KiB, vram %u KiB, vram uploads queued %u KiB), tex fmt KiB (count): %s, tex create "
	            "failed %u, tex placed in vram %u, tex not staged %u, vb reserve refusals %u, linear reclaims %u, pool peak "
	            "%u KiB, pool dropped %u",
	            linearFree, (unsigned int)(g_linearLowest / 1024), (unsigned int)(g_vbLinearBytes / 1024),
	            (unsigned int)(g_vbLinearMost / 1024), (unsigned int)(g_deferredBytes / 1024), g_texCount,
	            (unsigned int)(g_texLinearBytes / 1024), (unsigned int)(g_texVramBytes / 1024),
	            (unsigned int)(queued / 1024), formats, g_texCreateFailures, g_texVramPlaced, g_texDropped,
	            g_vbReserveRefusals, g_linearReclaims, (unsigned int)((g_vertexPoolPeak + 1023u) / 1024u),
	            g_vertexPoolDropped);
	g_linearLowest = linearSpaceFree();
	g_vbLinearMost = g_vbLinearBytes;
	g_texCreateFailures = 0;
	g_texVramPlaced = 0;
	g_texDropped = 0;
	g_vbReserveRefusals = 0;
	g_linearReclaims = 0;
	g_vertexPoolPeak = 0;
	g_vertexPoolDropped = 0;
}

/* Called after C3D_FrameEnd: C3D_GetCmdBufUsage is the share of the command buffer this frame used */
static void ctrFrameSummary(unsigned int rightEyeBatches) {
	u64 now = osGetTime();
	u64 summaryStart;
	CtrSoundCounters sound;
	char mix[256];
	if(g_summaryTime != 0 && now - g_summaryTime < CTR_FRAME_SUMMARY_INTERVAL_MS) {
		return;
	}
	summaryStart = svcGetSystemTick();
	ctrTakeSoundCounters(&sound);
	ctrFormatMixStats(mix, sizeof(mix));
	if(g_summaryTime != 0) {
		u64 elapsed = now - g_summaryTime;
		/* Frames ended since the last line: the renderer's counters cover exactly these */
		unsigned int frames = g_frames - g_summaryFrames;
		unsigned int fpsTenths, heapUsed, linearFree, submitTenths, flushTenths, rightEyeTenths;
		unsigned int gpuTenths[4]; /* gpu draw avg and max, c3d cpu avg and max (g_gpuDraw, g_c3dCpu) */
		char adaptive[96];
		char quality[160];
		/* The flushes and waits inside the submits are reported on their own */
		u64 submitTicks = g_submitTicks > g_submitNestedTicks ? g_submitTicks - g_submitNestedTicks : 0;
		/* Integer arithmetic only: formatting a float may allocate (see ctrDebugLog) */
		fpsTenths = (unsigned int)(((u64)frames * 10000u + elapsed / 2) / elapsed);
		ctrMemoryKiB(&heapUsed, &linearFree);
		submitTenths = ctrTicksTenthsMs(submitTicks / frames);
		flushTenths = ctrTicksTenthsMs(g_flushTicks / frames);
		rightEyeTenths = ctrTicksTenthsMs(g_rightEyeTicks / frames);
		gpuTenths[0] = g_gpuDraw.samples ? ctrTenthsMs(g_gpuDraw.usSum / g_gpuDraw.samples) : 0u;
		gpuTenths[1] = ctrTenthsMs(g_gpuDraw.usMax);
		gpuTenths[2] = g_c3dCpu.samples ? ctrTenthsMs(g_c3dCpu.usSum / g_c3dCpu.samples) : 0u;
		gpuTenths[3] = ctrTenthsMs(g_c3dCpu.usMax);
		ctrFormatAdaptiveStereo(adaptive, sizeof(adaptive));
		ctrFormatAdaptiveQuality(quality, sizeof(quality));
		ctrDebugLog("arx: frame %u, %u.%u fps, draw calls %u, triangles %u, tex uploads %u (%u texels), 3D slider %d%%, %s, "
		            "%s, right eye batches %u, top wide %u, cmdbuf %d%%, heap used %u KiB, linear free %u KiB, vram free %u KiB, "
		            "update avg %u max %u ms, render avg %u max %u ms, present avg %u max %u ms, gpu wait avg %u max %u ms, "
		            "gpu draw avg %u.%u max %u.%u ms, c3d cpu avg %u.%u max %u.%u ms, "
		            "render cpu: submit avg %u.%u ms, flush avg %u.%u ms, right eye replay avg %u.%u ms, late swap waits %u, "
		            "sound update %u x avg %u max %u ms (lock wait avg %u max %u, al avg %u max %u, io avg %u max %u), "
		            "sources %u, lock busy %u%s, cpu ~%u MHz",
		            g_frames, fpsTenths / 10, fpsTenths % 10, g_drawCalls, g_drawnTriangles, g_texUploads, g_texUploadTexels,
		            (int)(g_slider * 100.f + .5f), adaptive, quality, rightEyeBatches, ctrIsWideFrame() ? 1u : 0u,
		            (int)(C3D_GetCmdBufUsage() * 100.f + .5f),
		            heapUsed, linearFree, (unsigned int)(vramSpaceFree() / 1024),
		            ctrPhaseAvgMs(CTR_PHASE_UPDATE), ctrMs(g_phaseMax[CTR_PHASE_UPDATE]), ctrPhaseAvgMs(CTR_PHASE_RENDER),
		            ctrMs(g_phaseMax[CTR_PHASE_RENDER]), ctrPhaseAvgMs(CTR_PHASE_PRESENT), ctrMs(g_phaseMax[CTR_PHASE_PRESENT]),
		            ctrTicksMs(g_gpuWaitTicks / frames), ctrTicksMs(g_gpuWaitTicksMax), gpuTenths[0] / 10, gpuTenths[0] % 10,
		            gpuTenths[1] / 10, gpuTenths[1] % 10, gpuTenths[2] / 10, gpuTenths[2] % 10, gpuTenths[3] / 10,
		            gpuTenths[3] % 10, submitTenths / 10, submitTenths % 10,
		            flushTenths / 10, flushTenths % 10, rightEyeTenths / 10, rightEyeTenths % 10, g_swapWaitFrames,
		            sound.passes, ctrSoundAvgMs(&sound, CTR_SOUND_PASS), ctrMs(sound.usMax[CTR_SOUND_PASS]),
		            ctrSoundAvgMs(&sound, CTR_SOUND_LOCK_WAIT), ctrMs(sound.usMax[CTR_SOUND_LOCK_WAIT]),
		            ctrSoundAvgMs(&sound, CTR_SOUND_AL), ctrMs(sound.usMax[CTR_SOUND_AL]),
		            ctrSoundAvgMs(&sound, CTR_SOUND_IO), ctrMs(sound.usMax[CTR_SOUND_IO]),
		            __atomic_load_n(&g_soundSources, __ATOMIC_RELAXED), sound.lockBusy, mix, ctrMeasureCpuMHz());
		ctrQualityStepLine();
		ctrMemorySummary();
		ctrProfileSummary(frames);
	}
	g_summaryTime = now;
	g_summaryFrames = g_frames;
	ctrResetIntervalCounters();
	/* The lines just written (through to the SD card) belong to the next interval, under their own tag */
	ctrProfileChargeChild("frame summary write", svcGetSystemTick() - summaryStart);
}

/*
 * Before a frame is submitted. The GPU writes it into the screens' back buffers at the end of its work, and a back
 * buffer is still on the screen until the previous frame's swap has been presented at a VBlank. ctrEnsureFrame only
 * waits for that VBlank if the frame started less than one VBlank after the previous one: a frame that started
 * later, but right after a long wait for the GPU, and took little time to draw, could overwrite the picture on the
 * screen. Such a frame waits here (rare: a light frame after a heavy one). Not part of the gpu wait (this is the
 * engine's present phase): the summary line counts these frames.
 */
static void ctrWaitForSwap(void) {
	u64 start;
	if(g_exitRequested || (!gspIsPresentPending(GSP_SCREEN_TOP) && !gspIsPresentPending(GSP_SCREEN_BOTTOM))) {
		return;
	}
	g_swapWaitFrames++;
	start = svcGetSystemTick();
	/* Bounded: should the GSP not take the swap, a torn frame beats a hang */
	while((gspIsPresentPending(GSP_SCREEN_TOP) || gspIsPresentPending(GSP_SCREEN_BOTTOM))
	      && svcGetSystemTick() - start < 2 * CTR_VBLANK_TICKS) {
		gspWaitForAnyEvent();
	}
}

void ctrEndFrame(void) {
	unsigned int rightEyeBatches = 0;
	if(!g_inFrame) {
		/* A frame announced by ctrBeginFrame with no clear and no draw: nothing to present, the screens keep the
		 * last frame */
		g_framePending = false;
		return;
	}
	ctrFlushBatch();
	if(g_stereo) {
		const u64 start = svcGetSystemTick();
		u64 replay;
		rightEyeBatches = ctrDrawRightEye();
		replay = svcGetSystemTick() - start;
		g_rightEyeTicks += replay;
		ctrProfileChargeChild("right eye replay", replay);
	}
	/* Every draw of the frame is queued: which targets it drew on is known */
	ctrIssueClears();
	/* What the frame's batches set, right eye included (g_flushCounts) */
	ctrProfileCount("flush bufinfo full", g_flushCounts.bufFull);
	ctrProfileCount("flush bufinfo base", g_flushCounts.bufBase);
	ctrProfileCount("flush target switches", g_flushCounts.targets);
	ctrProfileCount("flush tex binds", g_flushCounts.texBinds);
	ctrProfileCount("flush tex unbinds", g_flushCounts.texUnbinds);
	ctrProfileCount("flush program switches", g_flushCounts.programs);
	ctrProfileCount("flush batches opaque", g_flushCounts.opaque);
	ctrProfileCount("flush batches blended", g_flushCounts.blended);
	ctrProfileCount("flush batches alphatest", g_flushCounts.alphaTest);
	/* citro3d keeps the C3D_Tex pointer and reads it again after an APT resume; it may point into the
	 * right eye records (reallocated) or at a texture destroyed later, and every textured batch binds anew */
	C3D_TexBind(0, NULL);
	ctrHangScopeBegin("ctrWaitForSwap");
	ctrWaitForSwap();
	ctrHangScopeEnd();
	ctrHangScopeBegin("C3D_FrameEnd");
	C3D_FrameEnd(0);
	ctrHangScopeEnd();
	ctrNoteGpuTime(&g_c3dCpu, C3D_GetProcessingTime());
	g_gpuDrawPending = true;
	g_inFrame = false;
	g_frames++;
	ctrFrameSummary(rightEyeBatches);
}
