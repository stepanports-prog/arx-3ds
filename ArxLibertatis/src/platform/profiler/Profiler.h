/*
 * Copyright 2014-2022 Arx Libertatis Team (see the AUTHORS file)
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

#ifndef ARX_PLATFORM_PROFILER_PROFILER_H
#define ARX_PLATFORM_PROFILER_PROFILER_H

#include <string>
#include <string_view>

#include "Configure.h"

#include "core/TimeTypes.h"
#include "platform/Platform.h"

#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#include "platform/ctr/CtrHang.h"
#endif

namespace profiler {

//! Initialize the Profiler
void initialize();

//! Write the collected profile data to disk
void flush();

void registerThread(std::string_view threadName);
void unregisterThread();

#if BUILD_PROFILER_INSTRUMENT

class Scope {
	
	const char * m_tag;
	PlatformInstant m_startTime;
	
public:
	
	explicit Scope(const char * tag) noexcept;
	~Scope();
	
};

#elif ARX_HAVE_3DS

/*!
 * Scope of the 3DS frame profile (platform/ctr/CtrSystem.h), always built in: the main thread's self and inclusive
 * time per tag, printed with the frame summary lines in sdmc:/arx-debug.txt. Two calls and two system ticks per
 * scope; one check when the profile is off ([misc] frame_profile_3ds) and one call on other threads.
 */
class CtrScope {
	
	const char * m_tag;
	unsigned long long m_start;
	
public:
	
	explicit CtrScope(const char * tag) noexcept
		: m_tag(tag)
		, m_start(g_ctrFrameProfileEnabled ? ctrProfileScopeBegin() : 0)
	{ ctrHangScopeBegin(tag); }
	
	CtrScope(const CtrScope &) = delete;
	CtrScope & operator=(const CtrScope &) = delete;
	
	~CtrScope() {
		ctrHangScopeEnd();
		if(m_start) {
			ctrProfileScopeEnd(m_tag, m_start);
		}
	}
	
};

#endif // BUILD_PROFILER_INSTRUMENT

} // namespace profiler

#if BUILD_PROFILER_INSTRUMENT
	#define ARX_PROFILE(tag)           profiler::Scope profileScopeTag##__LINE__(#tag)
	#define ARX_PROFILE_FUNC()         profiler::Scope profileScopeFunc##__LINE__(__FUNCTION__)
#elif ARX_HAVE_3DS
	#define ARX_PROFILE(tag)           profiler::CtrScope BOOST_PP_CAT(profileScopeTag, __LINE__)(#tag)
	#define ARX_PROFILE_FUNC()         profiler::CtrScope BOOST_PP_CAT(profileScopeFunc, __LINE__)(__FUNCTION__)
#else
	#define ARX_PROFILE(tag)           ARX_DISCARD(tag)
	#define ARX_PROFILE_FUNC()         ARX_DISCARD()
#endif // BUILD_PROFILER_INSTRUMENT

/*!
 * \def ARX_PROFILE_DETAIL(tag)
 * \def ARX_PROFILE_FUNC_DETAIL()
 * Scopes entered many times per frame (per entity, per collision or damage test): ARX_PROFILE and ARX_PROFILE_FUNC
 * for the instrumented profiler, left out of the 3DS frame profile, where two system ticks per call add up. There
 * their time stays in the self time of the scope around them.
 */
#if BUILD_PROFILER_INSTRUMENT || !ARX_HAVE_3DS
	#define ARX_PROFILE_DETAIL(tag)    ARX_PROFILE(tag)
	#define ARX_PROFILE_FUNC_DETAIL()  ARX_PROFILE_FUNC()
#else
	#define ARX_PROFILE_DETAIL(tag)    ARX_DISCARD(tag)
	#define ARX_PROFILE_FUNC_DETAIL()  ARX_DISCARD()
#endif

/*!
 * \def ARX_PROFILE_COUNT(tag, n)
 * Add n to a counter of the 3DS frame profile ("counts" line): tag is a string literal, n an unsigned count,
 * evaluated only while the profile is on. Elsewhere nothing, and n is not evaluated.
 */
#if ARX_HAVE_3DS
	#define ARX_PROFILE_COUNT(tag, n) \
		(g_ctrFrameProfileEnabled ? ctrProfileCount(tag, static_cast<unsigned int>(n)) : void())
#else
	#define ARX_PROFILE_COUNT(tag, n)  ARX_DISCARD(tag, n)
#endif

#endif // ARX_PLATFORM_PROFILER_PROFILER_H
