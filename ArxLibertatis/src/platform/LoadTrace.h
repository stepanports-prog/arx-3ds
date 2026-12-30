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

#ifndef ARX_PLATFORM_LOADTRACE_H
#define ARX_PLATFORM_LOADTRACE_H

#include "Configure.h"

/*!
 * \file
 * Timing of the game start and of level loads: on the 3DS, "load:" stage lines in sdmc:/arx-debug.txt
 * with the self time of the leaf operations in between (platform/ctr/CtrLoadTrace.h).
 * Elsewhere every hook compiles to nothing and its arguments are not evaluated.
 *
 * ARX_LOAD_TRACE_STAGE(name) - one stage line, name is a const char *
 * ARX_LOAD_TRACE_SCOPE(var, counter, units) - time the rest of the enclosing block for a CTR_LOAD_* counter
 * ARX_LOAD_TRACE_SET_UNITS(var, units) - change the units the scope adds to its counter when it closes
 */

#if ARX_HAVE_3DS

#include <stddef.h>

#include "platform/ctr/CtrLoadTrace.h"

namespace platform {

//! A timed scope of a CtrLoadTrace counter, closed when the object goes out of scope
class LoadTraceScope {

	unsigned int m_units;

public:

	LoadTraceScope(CtrLoadCounter counter, size_t units)
		: m_units(static_cast<unsigned int>(units))
	{
		ctrLoadScopeBegin(counter);
	}

	LoadTraceScope(const LoadTraceScope &) = delete;
	LoadTraceScope & operator=(const LoadTraceScope &) = delete;

	~LoadTraceScope() {
		ctrLoadScopeEnd(m_units);
	}

	void setUnits(size_t units) {
		m_units = static_cast<unsigned int>(units);
	}

};

} // namespace platform

#define ARX_LOAD_TRACE_STAGE(name) ctrLoadStage(name)
#define ARX_LOAD_TRACE_SCOPE(var, counter, units) ::platform::LoadTraceScope var(counter, units)
#define ARX_LOAD_TRACE_SET_UNITS(var, units) var.setUnits(units)

#else

#define ARX_LOAD_TRACE_STAGE(name) ((void)0)
#define ARX_LOAD_TRACE_SCOPE(var, counter, units) ((void)0)
#define ARX_LOAD_TRACE_SET_UNITS(var, units) ((void)0)

#endif

#endif // ARX_PLATFORM_LOADTRACE_H
