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

#include "audio/ReadAheadFileHandle.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "platform/Platform.h"

namespace audio {

ReadAheadFileHandle::ReadAheadFileHandle(std::unique_ptr<PakFileHandle> file)
	: m_file(std::move(file))
	, m_size(UnknownSize)
	, m_filePos(0)
	, m_pos(0)
	, m_bufferStart(0)
	, m_bufferSize(0)
	, m_chunk(MinChunk)
{
	int size = m_file->seek(SeekEnd, 0);
	if(size >= 0) {
		m_size = size_t(size);
		if(m_size <= WholeFileMax) {
			// The first refill reads the whole file (refills never read past its end)
			m_chunk = std::max(m_size, MinChunk);
		}
	}
	if(m_file->seek(SeekSet, 0) < 0) {
		m_filePos = UnknownSize; // position unknown: the next read seeks first
	}
}

bool ReadAheadFileHandle::seekFile(size_t pos) {
	if(m_filePos != pos) {
		if(pos > size_t(std::numeric_limits<int>::max()) || m_file->seek(SeekSet, int(pos)) < 0) {
			return false;
		}
		m_filePos = pos;
	}
	return true;
}

size_t ReadAheadFileHandle::readFile(char * buf, size_t size) {
	if(m_size != UnknownSize) {
		size = std::min(size, m_size - std::min(m_size, m_pos));
	}
	if(size == 0 || !seekFile(m_pos)) {
		return 0;
	}
	size_t read = m_file->read(buf, size);
	m_filePos += read;
	return read;
}

size_t ReadAheadFileHandle::read(void * buf, size_t size) {
	
	char * out = static_cast<char *>(buf);
	size_t done = 0;
	
	while(done < size) {
		
		if(m_pos >= m_bufferStart && m_pos < m_bufferStart + m_bufferSize) {
			size_t count = std::min(size - done, m_bufferStart + m_bufferSize - m_pos);
			std::memcpy(out + done, m_buffer.data() + (m_pos - m_bufferStart), count);
			done += count;
			m_pos += count;
			continue;
		}
		
		if(m_size != UnknownSize && m_pos >= m_size) {
			// At the end of the file: keep the buffer, a file read whole stays whole for a seek back
			break;
		}
		
		if(size - done >= m_chunk) {
			// What is left is larger than a refill: read it directly
			size_t read = readFile(out + done, size - done);
			done += read;
			m_pos += read;
			break;
		}
		
		m_buffer.resize(m_chunk);
		m_bufferStart = m_pos;
		m_bufferSize = readFile(m_buffer.data(), m_chunk);
		m_chunk = std::min(m_chunk * 2, MaxChunk);
		if(m_bufferSize == 0) {
			break;
		}
	}
	
	return done;
}

int ReadAheadFileHandle::seek(Whence whence, int offset) {
	
	size_t base;
	switch(whence) {
		case SeekSet: base = 0; break;
		case SeekCur: base = m_pos; break;
		case SeekEnd: {
			if(m_size == UnknownSize) {
				int pos = m_file->seek(SeekEnd, offset);
				if(pos >= 0) {
					m_pos = m_filePos = size_t(pos);
				}
				return pos;
			}
			base = m_size;
			break;
		}
		default: return -1;
	}
	
	s64 pos = s64(base) + offset;
	if(pos < 0 || pos > std::numeric_limits<int>::max()) {
		return -1;
	}
	
	m_pos = size_t(pos);
	
	return int(pos);
}

size_t ReadAheadFileHandle::tell() {
	return m_pos;
}

} // namespace audio
