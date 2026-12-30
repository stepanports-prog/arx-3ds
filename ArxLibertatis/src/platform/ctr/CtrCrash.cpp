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

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <new>
#include <typeinfo>

#include <malloc.h>

#include <cxxabi.h>
#include <unwind.h>

#include "platform/ctr/CtrLoadTrace.h"
#include "platform/ctr/CtrSystem.h"

/*
 * The C++ half of the crash report (CtrSystem.c, ctrCrashReport): the std::terminate() handler, the exception
 * being handled and where it was thrown. An uncaught exception on any thread ends in std::terminate(); the default
 * handler of devkitARM's libstdc++ just calls abort(), and no "terminate called after throwing" message is printed.
 *
 * std::terminate() is noexcept and has no unwind tables (EXIDX_CANTUNWIND), so a backtrace from the handler stops
 * there. Instead every throw keeps its own (the link wraps __cxa_throw): exceptions are rare in the engine, and the
 * walk only reads the unwind tables, without the heap.
 */

namespace {

[[noreturn]] void ctrOnTerminate() {
	ctrCrashReport("std::terminate()", __builtin_return_address(0));
	std::abort();
}

const unsigned int maxThrowFrames = 40;

//! The last throw of the thread: its type and the return addresses from __wrap___cxa_throw up to main
struct ThrowTrace {
	const std::type_info * type;
	unsigned int frames;
	unsigned long count;
	unsigned long ip[maxThrowFrames];
};

thread_local ThrowTrace g_lastThrow;

_Unwind_Reason_Code ctrTraceFrame(_Unwind_Context * context, void * arg) {
	ThrowTrace & trace = *static_cast<ThrowTrace *>(arg);
	if(trace.frames >= maxThrowFrames) {
		return _URC_END_OF_STACK;
	}
	trace.ip[trace.frames++] = static_cast<unsigned long>(_Unwind_GetIP(context));
	return _URC_NO_REASON;
}

} // anonymous namespace

typedef void (*ExceptionDestructor)(void * object);
extern "C" [[noreturn]] void __real___cxa_throw(void * object, std::type_info * type, ExceptionDestructor destructor);
extern "C" [[noreturn]] void __wrap___cxa_throw(void * object, std::type_info * type, ExceptionDestructor destructor);

void __wrap___cxa_throw(void * object, std::type_info * type, ExceptionDestructor destructor) {
	ThrowTrace & trace = g_lastThrow;
	trace.type = type;
	trace.frames = 0;
	trace.count++;
	_Unwind_Backtrace(ctrTraceFrame, &trace);
	__real___cxa_throw(object, type, destructor);
}

unsigned int ctrCrashThrowTrace(char * buffer, unsigned int size) {
	const ThrowTrace & trace = g_lastThrow;
	if(size == 0) {
		return 0;
	}
	buffer[0] = '\0';
	// Only if it threw the exception being handled now
	if(trace.frames == 0 || trace.type != abi::__cxa_current_exception_type()) {
		return 0;
	}
	unsigned int length = unsigned(std::snprintf(buffer, size, " (throw %lu of the thread)", trace.count));
	unsigned int frames = 0;
	// Frame 0 is __wrap___cxa_throw itself
	for(unsigned int i = 1; i < trace.frames && length + 10 <= size; i++, frames++) {
		length += unsigned(std::snprintf(buffer + length, size - length, " %08lx", trace.ip[i]));
	}
	return frames;
}

void ctrCrashInstall(void) {
	std::set_terminate(ctrOnTerminate);
}

void ctrCrashDescribeException(void) {
	
	const std::type_info * type = abi::__cxa_current_exception_type();
	if(!type) {
		ctrTraceEvent("crash: no exception being handled");
		return;
	}
	
	// Uses no heap: the mangled name and what()
	char line[512];
	const char * mangled = type->name();
	try {
		throw;
	} catch(const std::exception & e) {
		std::snprintf(line, sizeof(line), "crash: exception %s, what(): %s", mangled, e.what());
	} catch(...) {
		std::snprintf(line, sizeof(line), "crash: exception %s (not a std::exception)", mangled);
	}
	ctrTraceEvent(line);
	
	// May allocate, and fail after a std::bad_alloc
	int status = -1;
	char * demangled = abi::__cxa_demangle(mangled, nullptr, nullptr, &status);
	if(demangled && status == 0) {
		std::snprintf(line, sizeof(line), "crash: exception type %s", demangled);
		ctrTraceEvent(line);
	}
	std::free(demangled);
	
}

/*
 * operator new as in libstdc++ (malloc, the new handler, std::bad_alloc), plus one line in sdmc:/arx-debug.txt
 * when it fails: the size asked for and the heap at that moment. "Room to grow" is what sbrk can still add above
 * the arena: a request larger than every free block in the arena fails once it is smaller than the request
 * (largest free was wrong until build 21:11, see ctrLargestFreeKiB). operator new[] and the nothrow forms of
 * libstdc++ call this one.
 */
void * operator new(std::size_t size) {
	if(size == 0) {
		size = 1;
	}
	while(true) {
		if(void * memory = std::malloc(size)) {
			return memory;
		}
		if(std::new_handler handler = std::get_new_handler()) {
			handler();
			continue;
		}
		// Before the probes: what malloc saw
		struct mallinfo mi = mallinfo();
		const unsigned int room = ctrHeapRoomKiB();
		char line[256];
		std::snprintf(line, sizeof(line), "allocation of %lu bytes failed: heap arena %u KiB, used %u KiB, "
		              "free in the arena %u KiB, room to grow %u KiB, largest free %u KiB (0: not the main thread)",
		              static_cast<unsigned long>(size), static_cast<unsigned int>(mi.arena / 1024),
		              static_cast<unsigned int>(mi.uordblks / 1024), static_cast<unsigned int>(mi.fordblks / 1024),
		              room, ctrLargestFreeKiB());
		ctrTraceEvent(line);
		throw std::bad_alloc();
	}
}
