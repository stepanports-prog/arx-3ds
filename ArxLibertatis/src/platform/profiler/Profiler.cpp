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

#include "platform/profiler/Profiler.h"

#if BUILD_PROFILER_INSTRUMENT

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <map>
#include <iomanip>
#include <string.h>
#include <vector>

#include <boost/algorithm/string/join.hpp>
#include <boost/container/flat_map.hpp>

#include "io/fs/FilePath.h"
#include "io/fs/FileStream.h"
#include "io/log/Logger.h"

#include "platform/Thread.h"
#include "platform/Time.h"
#include "platform/profiler/ProfilerDataFormat.h"

#include "util/String.h"

#include "Configure.h"

#include <cstdint>
#include <type_traits>

//! Thread ids are stored as 64-bit integers; on some platforms (3DS, macOS) pthread_t is a pointer
static u64 profilerThreadId(thread_id_type id) {
	if constexpr(std::is_pointer_v<thread_id_type>) {
		return u64(reinterpret_cast<uintptr_t>(id));
	} else {
		return u64(id);
	}
}

class Profiler {
	
public:
	
	Profiler();
	
	void flush();
	void reset();
	
	void registerThread(std::string_view threadName);
	void unregisterThread();
	
	void addProfilePoint(const char * tag, thread_id_type threadId,
	                     PlatformInstant startTime, PlatformInstant endTime);
	
private:
	
	static const u32 NB_SAMPLES = 100 * 1000;
	
	struct ProfilerSample {
		
		const char * tag = nullptr;
		thread_id_type threadId = thread_id_type(-1);
		PlatformInstant startTime;
		PlatformInstant endTime;
		
	};

	struct ProfilerThread {
		
		std::string threadName;
		thread_id_type threadId = thread_id_type(-1);
		PlatformInstant startTime;
		PlatformInstant endTime;
		
	};

	typedef std::map<thread_id_type, ProfilerThread> ThreadInfos;
	
	ThreadInfos        m_threads;
	
	std::array<ProfilerSample, NB_SAMPLES> m_samples;
	std::atomic<u32> m_writeIndex;
	volatile bool    m_canWrite;

	void writeProfileLog();

	//! Text summary of the recorded samples (inclusive time per tag) in the log
	void logSummary();

};


Profiler::Profiler() {
	reset();
}

void Profiler::reset() {
	m_writeIndex = 0;
	m_samples.fill(ProfilerSample());
	m_canWrite = true;
}

void Profiler::registerThread(std::string_view threadName) {
	thread_id_type threadId = Thread::getCurrentThreadId();
	ProfilerThread & thread = m_threads[threadId];
	thread.threadName = threadName;
	thread.threadId = threadId;
	thread.startTime = platform::getTime();
	thread.endTime = thread.startTime;
}
	
void Profiler::unregisterThread() {
	thread_id_type threadId = Thread::getCurrentThreadId();
	ProfilerThread & thread = m_threads[threadId];
	thread.endTime = platform::getTime();
}

void Profiler::addProfilePoint(const char * tag, thread_id_type threadId,
                               PlatformInstant startTime, PlatformInstant endTime) {
	
	while(!m_canWrite);
	
	u32 pos = m_writeIndex.fetch_add(1);
	
	ProfilerSample & sample = m_samples[pos % NB_SAMPLES];
	sample.tag = tag;
	sample.threadId = threadId;
	sample.startTime = startTime;
	sample.endTime = endTime;
}

void Profiler::flush() {
	
	m_canWrite = false;
	#if ARX_HAVE_3DS
	// On the console the binary dump may take long or fail to reach the SD card: log a readable summary first
	// and push it out before writing the file
	logSummary();
	Logger::flush();
	#endif
	writeProfileLog();
	reset();
}

void Profiler::logSummary() {

	struct TagStats {
		s64 totalUs = 0;
		s64 maxUs = 0;
		u32 calls = 0;
	};
	std::map<std::string_view, TagStats> stats;

	u32 index = 0;
	u32 numItems = m_writeIndex;
	if(numItems >= NB_SAMPLES) {
		index = numItems;
		numItems = NB_SAMPLES;
	}

	bool any = false;
	PlatformInstant first = 0;
	PlatformInstant last = 0;
	for(u32 i = 0; i < numItems; ++i, ++index) {
		const ProfilerSample & sample = m_samples[index % NB_SAMPLES];
		if(!sample.tag) {
			continue;
		}
		const s64 us = toUs(sample.endTime) - toUs(sample.startTime);
		TagStats & s = stats[sample.tag];
		s.totalUs += us;
		s.calls++;
		s.maxUs = std::max(s.maxUs, us);
		if(!any || sample.startTime < first) {
			first = sample.startTime;
		}
		if(!any || last < sample.endTime) {
			last = sample.endTime;
		}
		any = true;
	}

	std::vector<std::pair<std::string_view, TagStats>> sorted(stats.begin(), stats.end());
	std::sort(sorted.begin(), sorted.end(), [](const auto & a, const auto & b) {
		return a.second.totalUs > b.second.totalUs;
	});

	const s64 spanMs = any ? (toUs(last) - toUs(first)) / 1000 : 0;
	LogInfo << "Profile summary: " << numItems << " samples over " << spanMs << " ms, inclusive time per tag";
	size_t shown = 0;
	for(const auto & entry : sorted) {
		if(shown++ >= 40) {
			break;
		}
		const TagStats & s = entry.second;
		LogInfo << "  " << entry.first << ": calls " << s.calls << ", total " << s.totalUs / 1000 << " ms, avg "
		        << s.totalUs / s.calls << " us, max " << s.maxUs / 1000 << " ms";
	}

}


template <typename T>
void writeStruct(std::ofstream & out, T & data, size_t & pos) {
	out.write(reinterpret_cast<const char *>(&data), sizeof(T));
	pos += sizeof(T);
}

static void writeChunk(std::ofstream & out, ArxProfilerChunkType type, size_t dataSize, size_t & pos) {
	SavedProfilerChunkHeader chunk;
	chunk.type = type;
	chunk.size = dataSize;
	std::memset(chunk.padding, 0, sizeof(chunk.padding));
	writeStruct(out, chunk, pos);
	LogDebug("Writing chunk at offset " << pos << " type " << chunk.type << " size " << chunk.size);
}

class ProfilerStringTable {
	
public:
	
	ProfilerStringTable() = default;
	ProfilerStringTable(const ProfilerStringTable &) = delete;
	ProfilerStringTable & operator=(const ProfilerStringTable &) = delete;
	
	u32 add(std::string value) {
		
		boost::container::flat_map<std::string, u32>::iterator si = m_map.find(value);
		u32 stringIndex;
		
		if(si == m_map.end()) {
			m_list.push_back(value);
			stringIndex = u32(m_list.size() - 1);
			m_map[value] = stringIndex;
		} else {
			stringIndex = si->second;
		}
		
		return stringIndex;
	}
	
	size_t entries() {
		return m_list.size();
	}
	
	std::string data() {
		std::string result = boost::algorithm::join(m_list, std::string("\0", 1));
		return result;
	}
	
private:
	
	boost::container::flat_map<std::string, u32> m_map;
	std::vector<std::string> m_list;
	
};

void Profiler::writeProfileLog() {
	
	std::string filename = util::getDateTimeString() + ".arxprof";
	#if ARX_HAVE_3DS
	// The working directory of a 3DS title is not a usable place, write to the root of the SD card
	filename = "sdmc:/arx-" + filename;
	#endif
	LogInfo << "Writing profiler log to: " << filename;
	
	fs::ofstream out(fs::path(filename), std::ios::binary | std::ios::out);
	size_t pos = 0;
	
	u32 fileVersion = 1;
	
	LogDebug("Writing Header");
	
	SavedProfilerHeader header;
	std::strncpy(header.magic, profilerMagic, 8);
	header.version = fileVersion;
	std::memset(header.padding, 0, sizeof(header.padding));
	writeStruct(out, header, pos);
	
	LogDebug("Building string table");
	ProfilerStringTable stringTable;
	std::vector<SavedProfilerThread> threadsData;
	std::vector<SavedProfilerSample> samplesData;
	
	for(auto & entry : m_threads) {
		const ProfilerThread & thread = entry.second;
		u32 stringIndex = stringTable.add(thread.threadName);
		SavedProfilerThread saved;
		saved.stringIndex = stringIndex;
		saved.threadId = profilerThreadId(thread.threadId);
		saved.startTime = toUs(thread.startTime);
		saved.endTime = toUs(thread.endTime);
		threadsData.push_back(saved);
	}
	
	// Profile points
	u32 index = 0;
	u32 numItems = m_writeIndex;
	
	if(numItems >= NB_SAMPLES) {
		index = numItems;
		numItems = NB_SAMPLES;
	}
	
	for(u32 i = 0; i < numItems; ++i, ++index) {
		ProfilerSample & sample = m_samples[index % NB_SAMPLES];
		
		u32 stringIndex = stringTable.add(sample.tag);
		
		SavedProfilerSample saved;
		saved.stringIndex = stringIndex;
		saved.threadId = profilerThreadId(sample.threadId);
		saved.startTime = toUs(sample.startTime);
		saved.endTime = toUs(sample.endTime);
		samplesData.push_back(saved);
	}
	
	LogInfo << "Writing data: "
	" Strings " << stringTable.entries() <<
	", Threads " << threadsData.size() <<
	", Points "  << samplesData.size();
	
	{
		std::string stringsData = stringTable.data();
		size_t dataSize = stringsData.size() + 1; // termination
		writeChunk(out, ArxProfilerChunkType_Strings, dataSize, pos);
		out.write(stringsData.c_str(), std::streamsize(dataSize));
		pos += dataSize;
	}
	
	{
		size_t dataSize = threadsData.size() * sizeof(SavedProfilerThread);
		writeChunk(out, ArxProfilerChunkType_Threads, dataSize, pos);
		out.write(reinterpret_cast<const char *>(threadsData.data()), std::streamsize(dataSize));
		pos += dataSize;
	}
	
	{
		size_t dataSize = samplesData.size() * sizeof(SavedProfilerSample);
		writeChunk(out, ArxProfilerChunkType_Samples, dataSize, pos);
		out.write(reinterpret_cast<const char *>(samplesData.data()), std::streamsize(dataSize));
	}
	
	out.close();
}



static Profiler g_profiler;

void profiler::initialize() {
	LogInfo << "Profiler enabled";
	g_profiler.registerThread("main");
}

void profiler::flush() {
	g_profiler.flush();
}

void profiler::registerThread(std::string_view threadName) {
	g_profiler.registerThread(threadName);
}

void profiler::unregisterThread() {
	g_profiler.unregisterThread();
}


profiler::Scope::Scope(const char * tag) noexcept
	: m_tag(tag)
	, m_startTime(platform::getTime())
{
	arx_assert(tag != 0 && tag[0] != '\0');
}

profiler::Scope::~Scope() {
	g_profiler.addProfilePoint(m_tag, Thread::getCurrentThreadId(), m_startTime, platform::getTime());
}

#else

void profiler::initialize() {}
void profiler::flush() {}

void profiler::registerThread(std::string_view threadName) {
	ARX_UNUSED(threadName);
}

void profiler::unregisterThread() {}

#endif // BUILD_PROFILER_INSTRUMENT
