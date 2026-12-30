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

#include "io/ChunkedBuffer.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "platform/Platform.h"

ChunkedBuffer::ChunkedBuffer(size_t chunkSize) noexcept
	: m_chunkSize(chunkSize)
	, m_size(0)
{
	arx_assert(chunkSize > 0);
}

void ChunkedBuffer::append(const char * data, size_t size) {
	
	while(size > 0) {
		
		if(m_chunks.empty() || m_chunks.back().size == m_chunks.back().capacity) {
			std::unique_ptr<char[]> memory(new char[m_chunkSize]);
			const char * start = memory.get();
			m_chunks.push_back(Chunk{ std::move(memory), start, 0, m_chunkSize });
		}
		
		Chunk & chunk = m_chunks.back();
		arx_assert(chunk.memory);
		size_t count = std::min(size, chunk.capacity - chunk.size);
		std::memcpy(chunk.memory.get() + chunk.size, data, count);
		chunk.size += count;
		m_size += count;
		data += count;
		size -= count;
		
	}
	
}

void ChunkedBuffer::assignExternal(const char * data, size_t size) {
	
	clear();
	
	if(size > 0) {
		m_chunks.push_back(Chunk{ nullptr, data, size, size });
		m_size = size;
	}
	
}

void ChunkedBuffer::clear() noexcept {
	m_chunks.clear();
	m_size = 0;
}

ChunkedBuffer::Reader::Reader(ChunkedBuffer & buffer) noexcept
	: m_buffer(buffer)
	, m_chunk(0)
	, m_offset(0)
	, m_position(0)
	, m_released(0)
{ }

void ChunkedBuffer::Reader::skipFinishedChunks() noexcept {
	
	const std::vector<Chunk> & chunks = m_buffer.m_chunks;
	
	while(m_offset == chunks[m_chunk].size && m_chunk + 1 < chunks.size()) {
		m_chunk++;
		m_offset = 0;
	}
	
}

const char * ChunkedBuffer::Reader::read(size_t size) {
	
	if(size > remaining()) {
		return nullptr;
	}
	
	const std::vector<Chunk> & chunks = m_buffer.m_chunks;
	if(chunks.empty()) {
		// Nothing to point into for an empty read of an empty buffer
		static const char empty = 0;
		return &empty;
	}
	
	skipFinishedChunks();
	
	if(chunks[m_chunk].size - m_offset >= size) {
		arx_assert(chunks[m_chunk].data);
		const char * result = chunks[m_chunk].data + m_offset;
		m_offset += size;
		m_position += size;
		return result;
	}
	
	// The read crosses the end of the chunk: copy it into a block of its own, never reused before release()
	// as the caller may still hold the results of earlier reads
	m_joined.push_back(std::unique_ptr<char[]>(new char[size]));
	char * result = m_joined.back().get();
	
	size_t done = 0;
	while(done < size) {
		skipFinishedChunks();
		const Chunk & chunk = chunks[m_chunk];
		arx_assert(chunk.data);
		size_t count = std::min(size - done, chunk.size - m_offset);
		std::memcpy(result + done, chunk.data + m_offset, count);
		m_offset += count;
		done += count;
	}
	m_position += size;
	
	return result;
}

void ChunkedBuffer::Reader::release() noexcept {
	
	m_joined.clear();
	
	std::vector<Chunk> & chunks = m_buffer.m_chunks;
	if(chunks.empty()) {
		return;
	}
	
	skipFinishedChunks();
	
	// The chunk of the current position stays, external memory is a single chunk and so always stays
	for(; m_released < m_chunk; m_released++) {
		chunks[m_released].memory.reset();
		chunks[m_released].data = nullptr;
	}
	
}
