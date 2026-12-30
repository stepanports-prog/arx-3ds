/*
 * Copyright 2011-2022 Arx Libertatis Team (see the AUTHORS file)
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
/* Based on:
===========================================================================
ARX FATALIS GPL Source Code
Copyright (C) 1999-2010 Arkane Studios SA, a ZeniMax Media company.

This file is part of the Arx Fatalis GPL Source Code ('Arx Fatalis Source Code'). 

Arx Fatalis Source Code is free software: you can redistribute it and/or modify it under the terms of the GNU General Public 
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.

Arx Fatalis Source Code is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied 
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with Arx Fatalis Source Code.  If not, see 
<http://www.gnu.org/licenses/>.

In addition, the Arx Fatalis Source Code is also subject to certain additional terms. You should have received a copy of these 
additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Arx 
Fatalis Source Code. If not, please request a copy in writing from Arkane Studios at the address below.

If you have questions concerning this license or the applicable additional terms, you may contact in writing Arkane Studios, c/o 
ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.
===========================================================================
*/

#include "platform/SaveTiming.h"
#include "io/SaveBlock.h"
#include "io/BufferedWrite.h"

#include <cstdlib>
#include <utility>
#include <algorithm>
#include <limits>
#include <sstream>

#if ARX_HAVE_3DS
#include <algorithm>
#include <new>
#include <cstring>
#include <set>
#endif

#include <boost/range/adaptor/map.hpp>

#include <zlib.h>

#include "io/log/Logger.h"
#include "io/fs/Filesystem.h"
#include "io/Blast.h"
#include "io/resource/SpanPrefetch.h"

#include "platform/LoadTrace.h"
#include "platform/Platform.h"

#include "util/String.h"

static constexpr const u32 SAV_VERSION_OLD = (1 << 16) | 0;
static constexpr const u32 SAV_VERSION_RELEASE = (1 << 16) | 1;
static constexpr const u32 SAV_VERSION_DEFLATE = (2 << 16) | 0;
static constexpr const u32 SAV_VERSION_NOEXT = (2 << 16) | 1;

static constexpr const u32 SAV_COMP_NONE = 0;
static constexpr const u32 SAV_COMP_IMPLODE = 1;
static constexpr const u32 SAV_COMP_DEFLATE = 2;

static constexpr const u32 SAV_SIZE_UNKNOWN = 0xffffffff;

#ifdef ARX_DEBUG
static constexpr const char BADSAVCHAR[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ\\/.";
#endif

const char * SaveBlock::File::compressionName() const {
	switch(comp) {
		case None: return "none";
		case ImplodeCrypt: return "implode+crypt";
		case Deflate: return "deflate";
		default: return "(unknown)";
	}
}

bool SaveBlock::File::loadOffsets(std::istream & handle, u32 version) {
	
	if(version < SAV_VERSION_DEFLATE) {
		// ignore the size, calculate from chunks
		handle.seekg(4, std::istream::cur);
		uncompressedSize = size_t(-1);
	} else {
		u32 uncompressed;
		if(fs::read(handle, uncompressed).fail()) {
			return false;
		}
		uncompressedSize = (uncompressed == SAV_SIZE_UNKNOWN) ? size_t(-1) : uncompressed;
	}
	
	u32 nChunks;
	if(!fs::read(handle, nChunks)) {
		return false;
	}
	if(version < SAV_VERSION_DEFLATE && nChunks == 0) {
		nChunks = 1;
	}
	chunks.resize(nChunks);
	
	if(version < SAV_VERSION_DEFLATE) {
		// ignored
		handle.seekg(4, std::istream::cur);
		comp = File::ImplodeCrypt;
	} else {
		u32 compid;
		if(!fs::read(handle, compid)) {
			return false;
		}
		switch(compid) {
			case SAV_COMP_NONE: comp = File::None; break;
			case SAV_COMP_IMPLODE: comp = File::ImplodeCrypt; break;
			case SAV_COMP_DEFLATE: comp = File::Deflate; break;
			default: comp = File::Unknown;
		}
	}
	
	size_t size = 0;
	for(size_t i = 0; i < nChunks; i++) {
		
		u32 chunkSize;
		if(!fs::read(handle, chunkSize)) {
			return false;
		}
		size += chunkSize;
		
		u32 chunkOffset;
		if(!fs::read(handle, chunkOffset)) {
			return false;
		}
		
		chunks[i].size = chunkSize;
		chunks[i].offset = chunkOffset;
	}
	
	storedSize = size;
	
	return true;
}

void SaveBlock::File::writeEntry(std::ostream & handle, std::string_view name) const {
	
	handle.write(name.data(), name.length());
	handle.put('\0');
	
	u32 _uncompressedSize = (uncompressedSize == size_t(-1)) ? SAV_SIZE_UNKNOWN : uncompressedSize;
	fs::write(handle, _uncompressedSize);
	
	u32 nChunks = chunks.size();
	fs::write(handle, nChunks);
	
	u32 _comp;
	switch(comp) {
		case File::None: _comp = SAV_COMP_NONE; break;
		case File::ImplodeCrypt: _comp = SAV_COMP_IMPLODE; break;
		case File::Deflate: _comp = SAV_COMP_DEFLATE; break;
		case File::Unknown: _comp = u32(-1); break;
	}
	fs::write(handle, _comp);
	
	for(const Chunk & chunk : chunks) {
		
		u32 chunkSize = chunk.size;
		fs::write(handle, chunkSize);
		
		u32 chunkOffset = chunk.offset;
		fs::write(handle, chunkOffset);
		
	}
	
}

std::string SaveBlock::File::loadData(std::istream & handle, std::string_view name) const {
	
	LogDebug("Loading " << name << ' ' << storedSize << "b in " << chunks.size() << " chunks, "
	         << compressionName() << " -> " << int(uncompressedSize) << "b");
	
	std::string buffer;
	buffer.resize(storedSize);
	char * p = buffer.data();
	
	for(const Chunk & chunk : chunks) {
		ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_FILE_READ, chunk.size);
		handle.seekg(chunk.offset + 4);
		handle.read(p, chunk.size);
		p += chunk.size;
	}
	
	arx_assert(p == buffer.data() + storedSize);
	
	return decodeData(std::move(buffer), name);
}

std::string SaveBlock::File::decodeData(std::string buffer, std::string_view name) const {
	
	switch(comp) {
		
		case File::None: {
			arx_assert(uncompressedSize == storedSize);
			return buffer;
		}
		
		case File::ImplodeCrypt: {
			for(size_t i = 0; i < storedSize; i += 2) {
				buffer[i] = char(~u8(buffer[i]));
			}
			std::string uncompressed = blast(buffer, uncompressedSize);
			if(uncompressedSize != size_t(-1)
			   && uncompressed.size() != uncompressedSize) {
				LogError << "Error decompressing imploded " << name;
			}
			return uncompressed;
		}
		
		case File::Deflate: {
			arx_assert(uncompressedSize != size_t(-1));
			std::string uncompressed;
			uncompressed.resize(uncompressedSize);
			uLongf outSize = uLongf(uncompressedSize);
			Bytef * out = reinterpret_cast<Bytef *>(uncompressed.data());
			const Bytef * in = reinterpret_cast<const Bytef *>(buffer.data());
			int ret = uncompress(out, &outSize, in, uLongf(storedSize));
			if(ret != Z_OK) {
				LogError << "Error decompressing deflated " << name << ": " << zError(ret) << " (" << ret << ')';
				return std::string();
			}
			if(outSize != uncompressedSize) {
				LogError << "Unexpedect uncompressed size " << outSize << " while loading "
				         << name << ", expected " << uncompressedSize;
			}
			buffer.resize(outSize);
			return uncompressed;
		}
		
		default: {
			LogError << "Error decompressing " << name << ": unknown format";
			return std::string();
		}
		
	}
}

SaveBlock::SaveBlock(fs::path savefile) noexcept
	: m_savefile(std::move(savefile))
{ }

bool SaveBlock::loadFileTable() {
	
	m_handle.seekg(0);
	
	u32 fatOffset;
	if(fs::read(m_handle, fatOffset).fail()) {
		return false;
	}
	if(m_handle.seekg(fatOffset + 4).fail()) {
		LogError << "Cannot seek to FAT";
		return false;
	}
	m_totalSize = fatOffset;
	
	u32 version;
	if(fs::read(m_handle, version).fail()) {
		return false;
	}
	if(version != SAV_VERSION_DEFLATE && version != SAV_VERSION_RELEASE && version != SAV_VERSION_NOEXT) {
		LogWarning << "Unexpected savegame version: " << (version >> 16) << '.' << (version & 0xffff) << " for " << m_savefile;
	}
	
	u32 nFiles;
	if(fs::read(m_handle, nFiles).fail()) {
		return false;
	}
	nFiles = (version == SAV_VERSION_OLD) ? nFiles - 1 : nFiles;
	/*
	 * TODO switch back to std::unordered_map with C++20
	 * size_t hashMapSize = 1;
	 * while(hashMapSize < nFiles) {
	 * hashMapSize <<= 1;
	 * }
	 * if(nFiles > (hashMapSize * 3) / 4) {
	 * hashMapSize <<= 1;
	 * }
	 * m_files.rehash(hashMapSize);
	 */
	
	if(version == SAV_VERSION_OLD) {
		char c;
		do {
			c = static_cast<char>(m_handle.get());
		} while(c != '\0' && m_handle.good());
		File dummy;
		if(!dummy.loadOffsets(m_handle, version)) {
			return false;
		}
	}
	
	m_usedSize = 0;
	m_chunkCount = 0;
	
	for(u32 i = 0; i < nFiles; i++) {
		
		// Read the file name.
		std::string name;
		if(fs::read(m_handle, name).fail()) {
			return false;
		}
		if(version < SAV_VERSION_NOEXT) {
			util::makeLowercase(name);
			if(name.size() > 4 && !name.compare(name.size() - 4, 4, ".sav", 4)) {
				name.resize(name.size() - 4);
			}
		}
		
		File & file = m_files[std::move(name)];
		
		if(!file.loadOffsets(m_handle, version)) {
			return false;
		}
		
		m_usedSize += file.storedSize, m_chunkCount += file.chunks.size();
	}
	
	return true;
}

void SaveBlock::writeFileTable(std::string_view important) {
	
	LogDebug("writeFileTable " << m_savefile);
	
	u32 fatOffset = m_totalSize;
	m_handle.seekp(fatOffset + 4);
	
	fs::write(m_handle, SAV_VERSION_NOEXT);
	
	u32 nFiles = m_files.size();
	fs::write(m_handle, nFiles);
	
	auto ifile = m_files.find(important);
	if(ifile != m_files.end()) {
		ifile->second.writeEntry(m_handle, ifile->first);
	}
	
	for(auto file = m_files.begin(); file != m_files.end(); ++file) {
		if(file != ifile) {
			file->second.writeEntry(m_handle, file->first);
		}
	}
	
	m_handle.seekp(0);
	fs::write(m_handle, fatOffset);
	
}

bool SaveBlock::open(bool writable) {
	if(!fs::recover_file(m_savefile)) return false;
	
	LogDebug("opening savefile " << m_savefile << " writable=" << writable);
	
	#if ARX_HAVE_3DS
	clearPrefetch();
	#endif
	
	fs::fstream::openmode mode = fs::fstream::in | fs::fstream::binary | fs::fstream::ate;
	if(writable) {
		mode |= fs::fstream::out;
	}
	
	m_handle.clear();
	m_handle.open(m_savefile, mode);
	if(!m_handle.is_open()) {
		m_handle.clear();
		if(writable) {
			m_handle.open(m_savefile, mode | fs::fstream::trunc);
		}
		if(!m_handle.is_open()) {
			LogError << "Could not open " << m_savefile << " for "
			         << (writable ? "reading/writing" : "reading");
			return false;
		}
	}
	
	bool hadData = m_handle.tellg() > 0;
	if(hadData && !loadFileTable()) {
		LogError << "Broken save file";
		return false;
	}
	
	if(hadData) fs::remove(fs::path(m_savefile.string() + ".replace-backup"));
	return true;
}

bool SaveBlock::beginRewrite() {
	if(m_rewriting || m_deflate || !m_handle.good()) return false;
	m_stagePath = fs::path(m_savefile.string() + ".pending");
	m_rewritePath = fs::path(m_savefile.string() + ".new");
	m_stageBuffer.resize(32 * 1024);
	m_stage.clear();
	m_stageWriter.reset();
	m_stage.open(m_stagePath, fs::fstream::out | fs::fstream::binary | fs::fstream::trunc);
	if(!m_stage) return false;
	m_stageWriter = std::make_unique<io::BufferedWriteStream>(m_stage, m_stageBuffer.data(), m_stageBuffer.size(), [] {
		if(saveTiming::state.active) ++saveTiming::state.writes;
	});
	fs::write(*m_stageWriter, u32(0)); // Chunk offsets use the same four-byte header as a normal save block.
	m_stageSize = 0;
	m_rewriteFailed = false;
	m_rewriting = true;
	return true;
}

void SaveBlock::abortRewrite() {
	if(!m_rewriting) return;
	abortSave();
	m_stageWriter.reset();
	m_stage.close();
	m_changes.clear();
	m_removed.clear();
	fs::remove(m_stagePath);
	fs::remove(m_rewritePath);
	m_rewriting = false;
	m_rewriteFailed = false;
	m_handle.clear();
}

bool SaveBlock::finishRewrite(std::string_view important) {
	if(m_deflate || m_rewriteFailed) return false;
	if(!m_stageWriter) return false;
	m_stageWriter->flush();
	if(!*m_stageWriter || !m_stage.good()) return false;
	m_stageWriter.reset();
	m_stage.close();
	if(m_stage.fail()) return false;

	// Keep all original metadata until the complete replacement has been installed.
	Files outputFiles = m_files;
	for(const std::string & name : m_removed) outputFiles.erase(name);
	for(const auto & entry : m_changes) outputFiles[entry.first] = entry.second;
	struct Segment { size_t offset, size; File::Chunk * destination; bool staged; };
	std::vector<Segment> segments;
	size_t dataSize = 0;
	for(auto & entry : outputFiles) {
		File & file = entry.second;
		bool staged = m_changes.count(entry.first) != 0;
		for(File::Chunk & chunk : file.chunks) {
			if(chunk.size) segments.push_back({chunk.offset, chunk.size, &chunk, staged});
			if(chunk.size > std::numeric_limits<u32>::max() - 4 - dataSize) return false;
			dataSize += chunk.size;
		}
	}
	if(dataSize > std::numeric_limits<u32>::max() - 4) return false;
	// Read unchanged bytes in physical order, then new bytes in staging order. Logical chunk order is preserved
	// in the file table. This avoids thousands of scattered reads on the SD card, even for an old fragmented save.
	std::sort(segments.begin(), segments.end(), [](const Segment & a, const Segment & b) {
		return a.staged != b.staged ? a.staged < b.staged : a.offset < b.offset;
	});
	std::vector<char> readBuffer(32 * 1024), writeBuffer(32 * 1024);
	fs::ofstream outputFile(m_rewritePath, fs::fstream::out | fs::fstream::binary | fs::fstream::trunc);
	if(!outputFile) return false;
	io::BufferedWriteStream output(outputFile, writeBuffer.data(), writeBuffer.size(), [] {
		if(saveTiming::state.active) ++saveTiming::state.writes;
	});
	const u32 fatOffset = u32(dataSize);
	fs::write(output, fatOffset);
	fs::ifstream stageInput(m_stagePath, fs::fstream::in | fs::fstream::binary);
	if(!stageInput) return false;
	m_handle.clear();
	m_handle.flush();
	const auto oldSize = fs::file_size(m_savefile);
	if(oldSize == u64(-1)) return false;
	size_t outputOffset = 0, cachedAt = 0, cachedSize = 0;
	int cachedSource = -1;
	{
		saveTiming::Scope measure(saveTiming::RewriteData);
		for(const Segment & segment : segments) {
			std::istream & input = segment.staged ? static_cast<std::istream &>(stageInput) : m_handle;
			const size_t sourceSize = segment.staged ? m_stageSize + 4 : size_t(oldSize);
			size_t offset = segment.offset + 4, left = segment.size;
			if(offset > sourceSize || left > sourceSize - offset) return false;
			segment.destination->offset = outputOffset;
			while(left) {
				int source = segment.staged ? 1 : 0;
				if(cachedSource != source || offset < cachedAt || offset - cachedAt >= cachedSize) {
					cachedSource = source;
					cachedAt = offset;
					cachedSize = std::min(readBuffer.size(), sourceSize - offset);
					input.clear();
					input.seekg(offset);
					input.read(readBuffer.data(), cachedSize);
					if(!input) return false;
				}
				size_t count = std::min(left, cachedSize - (offset - cachedAt));
				output.write(readBuffer.data() + (offset - cachedAt), count);
				if(!output) return false;
				offset += count, left -= count, outputOffset += count;
			}
		}
	}
	{
		saveTiming::Scope measure(saveTiming::Table);
		fs::write(output, SAV_VERSION_NOEXT);
		fs::write(output, u32(outputFiles.size()));
		auto first = outputFiles.find(important);
		if(first != outputFiles.end()) first->second.writeEntry(output, first->first);
		for(const auto & entry : outputFiles) {
			if(&entry != (first == outputFiles.end() ? nullptr : &*first)) entry.second.writeEntry(output, entry.first);
		}
	}
	const auto expectedSize = output.tellp();
	{
		saveTiming::Scope measure(saveTiming::DiskFlush);
		output.flush();
		if(!output) return false;
		outputFile.close();
		if(outputFile.fail()) return false;
	}
	stageInput.close();
	// Read back the finished table and verify its contents and file size before touching the old archive.
	SaveBlock verified(m_rewritePath);
	if(!verified.open() || verified.m_files.size() != outputFiles.size()
	   || fs::file_size(m_rewritePath) != u64(expectedSize)) return false;
	for(const auto & entry : outputFiles) {
		auto it = verified.m_files.find(entry.first);
		if(it == verified.m_files.end() || it->second.storedSize != entry.second.storedSize
		   || it->second.uncompressedSize != entry.second.uncompressedSize
		   || it->second.comp != entry.second.comp || it->second.chunks.size() != entry.second.chunks.size()) return false;
		for(size_t i = 0; i < entry.second.chunks.size(); ++i) {
			if(it->second.chunks[i].size != entry.second.chunks[i].size
			   || it->second.chunks[i].offset != entry.second.chunks[i].offset) return false;
		}
	}
	verified.m_handle.close();
	m_handle.close();
	bool installed = fs::replace_file(m_rewritePath, m_savefile);
	if(installed) {
		// Publish metadata before reopening: even if allocating a stream buffer throws, it matches the committed file.
		m_files.swap(outputFiles);
		m_totalSize = m_usedSize = dataSize;
		m_chunkCount = segments.size();
		m_changes.clear();
		m_removed.clear();
		m_rewriting = false;
		fs::remove(m_stagePath);
		#if ARX_HAVE_3DS
		clearPrefetch();
		#endif
	}
	m_handle.clear();
	m_handle.open(m_savefile, fs::fstream::in | fs::fstream::out | fs::fstream::binary | fs::fstream::ate);
	return installed && m_handle.good();
}

bool SaveBlock::flush(std::string_view important) {
	saveTiming::Scope finalizeTiming(saveTiming::Flush);
	if(m_rewriting) return finishRewrite(important);
	
	arx_assert_msg(important.find_first_of(BADSAVCHAR) == std::string_view::npos,
	               "bad save filename: \"%s\"", std::string(important).c_str());
	
	#if ARX_HAVE_3DS
	clearPrefetch();
	#endif
	
	if((m_usedSize * 2 < m_totalSize || m_chunkCount > (m_files.size() * 4 / 3))) {
		saveTiming::Scope measure(saveTiming::Defrag);
		if(!defragment()) return false;
	}
	
	{
		saveTiming::Scope measure(saveTiming::Table);
		writeFileTable(important);
	}
	{
		saveTiming::Scope measure(saveTiming::DiskFlush);
		m_handle.flush();
	}
	
	return m_handle.good();
}

bool SaveBlock::defragment() {
	
	LogDebug("defragmenting " << m_savefile << " save: using " << m_usedSize << " / " << m_totalSize
	         << " b for " << m_files.size() << " files in " << m_chunkCount << " chunks");
	
	fs::path tempFileName = m_savefile;
	{
		int i = 0;
		do {
			std::ostringstream oss;
			oss << "defrag" << i++;
			tempFileName.set_ext(oss.str());
		} while(fs::exists(tempFileName));
	}
	
	fs::ofstream tempFile(tempFileName, fs::fstream::out | fs::fstream::binary | fs::fstream::trunc);
	if(!tempFile.is_open()) {
		LogWarning << "Could not open temporary save file for defragmenting: " << tempFileName;
		return false;
	}
	
	tempFile.seekp(4);
	
	#ifdef ARX_DEBUG
	size_t checkTotalSize = 0;
	#endif
	// Copied through a buffer of at most 64 KiB rather than one as large as the largest file
	std::vector<char> buffer(64 * 1024);
	for(const File & file : m_files | boost::adaptors::map_values) {
		
		if(file.storedSize == 0) {
			continue;
		}
		
		size_t copied = 0;
		for(const File::Chunk & chunk : file.chunks) {
			for(size_t done = 0; done < chunk.size && tempFile;) {
				const size_t count = std::min(buffer.size(), chunk.size - done);
				m_handle.seekg(chunk.offset + 4 + done);
				m_handle.read(buffer.data(), count);
				tempFile.write(buffer.data(), count);
				done += count;
			}
			copied += chunk.size;
		}
		
		arx_assert(copied == file.storedSize);
		ARX_UNUSED(copied);
		
		if(!tempFile) {
			break;
		}
		
		#ifdef ARX_DEBUG
		checkTotalSize += file.storedSize;
		#endif
	}
	
	if(!tempFile) {
		tempFile.close();
		fs::remove(tempFileName);
		LogWarning << "Failed to write defragmented save file: " << tempFileName;
		return false;
	}
	
	tempFile.flush(), tempFile.close(), m_handle.close();
	
	bool renamed = fs::replace_file(tempFileName, m_savefile);
	if(!renamed) {
		fs::remove(tempFileName);
		LogWarning << "Failed to move defragmented save file " << tempFileName << " to " << m_savefile;
	} else {
		
		size_t newTotalSize = 0;
		for(File & file : m_files | boost::adaptors::map_values) {
			if(file.storedSize != 0) {
				file.chunks.resize(1);
				file.chunks.front().offset = newTotalSize;
				file.chunks.front().size = file.storedSize;
				newTotalSize += file.storedSize;
			}
		}
		arx_assert(checkTotalSize == newTotalSize);
		
		m_usedSize = m_totalSize = newTotalSize;
		m_chunkCount = m_files.size();
		
	}
	
	m_handle.open(m_savefile, fs::fstream::in | fs::fstream::out | fs::fstream::binary | fs::fstream::ate);
	if(!m_handle.is_open()) {
		m_files.clear();
		LogError << "Failed to open defragmented save file: " << m_savefile;
		return false;
	}
	
	if(m_handle.tellg() < fs::fstream::pos_type(m_totalSize + 4)) {
		m_files.clear();
		m_handle.close();
		LogError << "Save file corrupted after defragmenting: " << m_savefile;
		return false;
	}
	
	return renamed;
}

bool SaveBlock::save(std::string && name, const char * data, size_t size) {
	
	if(size == 0) {
		#if ARX_HAVE_3DS
		clearPrefetch();
		#endif
		if(!m_handle) {
			return false;
		}
		File * file = &(m_rewriting ? m_changes : m_files)[std::move(name)];
		if(m_rewriting) *file = File();
		file->uncompressedSize = 0;
		file->comp = File::None;
		file->storedSize = 0;
		return true;
	}
	
	// In pieces: the compressed copy of a file took a second block as large as the file (hw, a save on level2
	// failed for the 700 KB of the level index with 11 MiB free in pieces of at most 512 KiB)
	if(!beginSave(std::move(name))) {
		return false;
	}
	writeSave(data, size);
	return endSave();
}

SaveBlock::~SaveBlock() {
	abortRewrite();
	if(m_deflate) {
		deflateEnd(m_deflate);
		delete m_deflate;
	}
}

bool SaveBlock::beginSave(std::string && name) {
	saveTiming::Scope measure(saveTiming::FileStart);
	
	#if ARX_HAVE_3DS
	clearPrefetch();
	#endif
	
	abortSave();
	
	if(!m_handle) {
		return false;
	}
	
	arx_assert_msg(name.find_first_of(BADSAVCHAR) == std::string::npos,
	               "bad save filename: \"%s\"", name.c_str());
	
	LogDebug("saving " << name);
	
	// Everything that allocates comes before the file entry changes
	static constexpr size_t DeflateOutSize = 16 * 1024;
	if(m_deflateOut.size() != DeflateOutSize) {
		m_deflateOut.resize(DeflateOutSize);
	}
	auto stream = std::make_unique<z_stream>();
	// A standard zlib stream with a 16 KiB window and smaller hash tables. Every zlib allocation
	// stays at most 32 KiB (well below a 64 KiB heap hole), on a fragmented 3DS heap.
	if(deflateInit2(stream.get(), 1, Z_DEFLATED, 14, 6, Z_DEFAULT_STRATEGY) != Z_OK) {
		LogError << "Could not start compressing " << name << " for the save";
		return false;
	}
	
	File * file;
	try {
		file = &(m_rewriting ? m_changes : m_files)[std::move(name)];
		if(m_rewriting) *file = File();
	} catch(...) {
		deflateEnd(stream.get());
		throw;
	}
	
	m_deflate = stream.release();
	m_pending = PendingSave();
	m_pending.file = file;
	file->comp = File::Deflate;
	
	return true;
}

void SaveBlock::storePending(const char * data, size_t size) {
	saveTiming::Scope measure(saveTiming::DataWrite);
	if(saveTiming::state.active) saveTiming::state.storedBytes += size;
	
	File & file = *m_pending.file;
	if(m_rewriting) {
		if(size == 0) return;
		if(file.chunks.empty()) file.chunks.emplace_back(0, m_stageSize);
		m_stageWriter->write(data, size);
		m_rewriteFailed |= !*m_stageWriter;
		file.chunks.back().size += size;
		m_stageSize += size;
		m_pending.stored += size;
		return;
	}
	
	while(size > 0) {
		
		if(!m_pending.appending && m_pending.chunk < file.chunks.size()) {
			File::Chunk & chunk = file.chunks[m_pending.chunk];
			if(m_pending.inChunk == chunk.size) {
				m_pending.chunk++;
				m_pending.inChunk = 0;
				continue;
			}
			size_t count = std::min(size, chunk.size - m_pending.inChunk);
			m_handle.seekp(chunk.offset + 4 + m_pending.inChunk);
			m_handle.write(data, count);
			if(saveTiming::state.active) ++saveTiming::state.writes;
			m_pending.inChunk += count;
			m_pending.stored += count;
			data += count, size -= count;
			continue;
		}
		
		if(!m_pending.appending) {
			file.chunks.emplace_back(0, m_totalSize);
			m_chunkCount++;
			m_pending.appending = true;
			m_pending.chunk = file.chunks.size() - 1;
			m_pending.inChunk = 0;
		}
		
		File::Chunk & chunk = file.chunks.back();
		m_handle.seekp(m_totalSize + 4);
		m_handle.write(data, size);
		if(saveTiming::state.active) ++saveTiming::state.writes;
		chunk.size += size;
		m_pending.inChunk += size;
		m_pending.stored += size;
		m_totalSize += size, m_usedSize += size;
		size = 0;
		
	}
	
}

bool SaveBlock::deflatePending(bool finish) {
	
	while(true) {
		
		m_deflate->next_out = reinterpret_cast<Bytef *>(m_deflateOut.data());
		m_deflate->avail_out = uInt(m_deflateOut.size());
		
		int ret;
		{
			saveTiming::Scope measure(saveTiming::Compress);
			ret = deflate(m_deflate, finish ? Z_FINISH : Z_NO_FLUSH);
		}
		if(ret == Z_STREAM_ERROR) {
			return false;
		}
		
		size_t produced = m_deflateOut.size() - m_deflate->avail_out;
		storePending(m_deflateOut.data(), produced);
		
		if(finish ? (ret == Z_STREAM_END) : (m_deflate->avail_in == 0 && m_deflate->avail_out != 0)) {
			return true;
		}
		
	}
	
}

bool SaveBlock::writeSave(const char * data, size_t size) {
	if(saveTiming::state.active) saveTiming::state.rawBytes += size;
	
	arx_assert(m_deflate && m_pending.file);
	
	while(size > 0 && !m_pending.failed) {
		const size_t count = std::min(size, size_t(1) << 30);
		m_deflate->next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data));
		m_deflate->avail_in = uInt(count);
		if(!deflatePending(false)) {
			m_pending.failed = true;
		}
		m_pending.uncompressed += count;
		data += count, size -= count;
	}
	
	return !m_pending.failed;
}

void SaveBlock::abortSave() {
	if(m_deflate) {
		m_pending.failed = true;
		endSave();
	}
}

bool SaveBlock::endSave() {
	
	arx_assert(m_deflate && m_pending.file);
	
	if(!m_pending.failed && !deflatePending(true)) {
		m_pending.failed = true;
	}
	deflateEnd(m_deflate);
	delete m_deflate, m_deflate = nullptr;
	
	File & file = *m_pending.file;
	if(m_rewriting) {
		file.storedSize = m_pending.stored;
		file.uncompressedSize = m_pending.uncompressed;
		m_rewriteFailed |= m_pending.failed || !*m_stageWriter || m_stage.fail();
		m_pending = PendingSave();
		return !m_rewriteFailed;
	}
	
	// The old chunks past the new end: the one written last keeps what was written into it, the others go
	size_t keep = m_pending.chunk;
	if(m_pending.appending || (m_pending.chunk < file.chunks.size() && m_pending.inChunk > 0)) {
		File::Chunk & chunk = file.chunks[m_pending.chunk];
		m_usedSize -= chunk.size - m_pending.inChunk;
		chunk.size = m_pending.inChunk;
		keep++;
	}
	for(size_t i = keep; i < file.chunks.size(); i++) {
		m_usedSize -= file.chunks[i].size;
		m_chunkCount--;
	}
	if(keep < file.chunks.size()) {
		file.chunks.erase(file.chunks.begin() + std::ptrdiff_t(keep), file.chunks.end());
	}
	
	file.storedSize = m_pending.stored;
	file.uncompressedSize = m_pending.uncompressed;
	const bool failed = m_pending.failed;
	m_pending = PendingSave();
	
	return !failed && !m_handle.fail();
}

void SaveBlock::remove(std::string_view name) {
	if(m_rewriting) {
		m_changes.erase(std::string(name));
		m_removed.emplace(name);
		return;
	}
	#if ARX_HAVE_3DS
	clearPrefetch();
	#endif
	if(auto it = m_files.find(name); it != m_files.end()) {
		m_files.erase(it);
	}
}

std::string SaveBlock::load(std::string_view name) {
	
	arx_assert_msg(name.find_first_of(BADSAVCHAR) == std::string_view::npos,
	               "bad save filename: \"%s\"", std::string(name).c_str());
	
	if(m_rewriting) {
		if(auto file = m_changes.find(name); file != m_changes.end()) {
			if(!m_stageWriter) return {};
			m_stageWriter->flush();
			fs::ifstream input(m_stagePath, fs::fstream::in | fs::fstream::binary);
			return file->second.loadData(input, name);
		}
		if(m_removed.count(name)) return {};
	}
	if(auto file = m_files.find(name); file != m_files.end()) {
		#if ARX_HAVE_3DS
		if(auto prefetched = m_prefetched.find(name); prefetched != m_prefetched.end()) {
			// Read ahead by prefetch(): taken for this one load
			std::string buffer = std::move(prefetched->second);
			m_prefetched.erase(prefetched);
			return file->second.decodeData(std::move(buffer), name);
		}
		#endif
		return file->second.loadData(m_handle, name);
	}
	
	return std::string();
}

bool SaveBlock::hasFile(std::string_view name) const {
	arx_assert_msg(name.find_first_of(BADSAVCHAR) == std::string_view::npos,
	               "bad save filename: \"%s\"", std::string(name).c_str());
	return m_changes.count(name) || (!m_removed.count(name) && m_files.count(name));
}

std::vector<std::string_view> SaveBlock::getFiles() const {
	
	std::vector<std::string_view> result;
	
	for(const auto & file : m_files) {
		if(!m_removed.count(file.first) && !m_changes.count(file.first)) result.push_back(file.first);
	}
	
	for(const auto & file : m_changes) result.push_back(file.first);
	return result;
}

std::string SaveBlock::load(const fs::path & savefile, std::string_view name) {
	
	arx_assert_msg(name.find_first_of(BADSAVCHAR) == std::string_view::npos,
	               "bad save filename: \"%s\"", std::string(name).c_str());
	
	LogDebug("reading savefile " << savefile);
	if(!fs::recover_file(savefile)) return {};
	
	fs::ifstream handle(savefile, fs::fstream::in | fs::fstream::binary);
	if(!handle.is_open()) {
		LogWarning << "Cannot open save file " << savefile;
		return std::string();
	}
	
	u32 fatOffset;
	if(fs::read(handle, fatOffset).fail()) {
		return std::string();
	}
	if(handle.seekg(fatOffset + 4).fail()) {
		LogError << "Cannot seek to FAT";
		return std::string();
	}
	
	u32 version;
	if(fs::read(handle, version).fail()) {
		return std::string();
	}
	if(version != SAV_VERSION_DEFLATE && version != SAV_VERSION_RELEASE && version != SAV_VERSION_NOEXT) {
		LogWarning << "Unexpected savegame version: " << version << " for " << savefile;
	}
	
	u32 nFiles;
	if(fs::read(handle, nFiles).fail()) {
		return std::string();
	}
	
	File file;
	
	for(u32 i = 0; i < nFiles; i++) {
		
		// Read the file name.
		std::string filename;
		if(fs::read(handle, filename).fail()) {
			return std::string();
		}
		if(version < SAV_VERSION_NOEXT) {
			util::makeLowercase(filename);
			if(filename.size() > 4 && !filename.compare(filename.size() - 4, 4, ".sav", 4)) {
				filename.resize(filename.size() - 4);
			}
		}
		
		if(!file.loadOffsets(handle, version)) {
			return std::string();
		}
		
		if(!i && version == SAV_VERSION_OLD) {
			continue;
		}
		
		if(filename != name) {
			file.chunks.clear();
			continue;
		}
		
		return file.loadData(handle, name);
	}
	
	return std::string();
}

#if ARX_HAVE_3DS

namespace {

struct PrefetchChunk {
	size_t file;   //!< Index of the file in the prefetch
	size_t offset; //!< Position of the chunk in the save block file
	size_t size;
	size_t target; //!< Position of the chunk in the stored contents of the file
};

} // anonymous namespace

void SaveBlock::prefetch(const std::vector<std::string> & names) try {
	
	clearPrefetch();
	
	if(!m_handle.is_open() || !m_handle) {
		return;
	}
	
	// The chunks of every listed file once, in list order until the budget is spent
	std::vector<Files::iterator> files;
	std::set<std::string_view> listed;
	std::vector<PrefetchChunk> chunks;
	size_t total = 0;
	for(const std::string & name : names) {
		
		auto file = m_files.find(name);
		if(file == m_files.end() || file->second.storedSize == 0 || file->second.storedSize > PREFETCH_MAX_SPAN
		   || !listed.insert(file->first).second) {
			continue;
		}
		
		if(total + file->second.storedSize > PREFETCH_MAX_TOTAL) {
			break;
		}
		total += file->second.storedSize;
		
		size_t target = 0;
		for(const File::Chunk & chunk : file->second.chunks) {
			chunks.push_back({ files.size(), chunk.offset + 4, chunk.size, target });
			target += chunk.size;
		}
		files.push_back(file);
	}
	
	std::sort(chunks.begin(), chunks.end(), [](const PrefetchChunk & a, const PrefetchChunk & b) {
		return a.offset < b.offset;
	});
	
	std::vector<std::string> contents(files.size());
	for(size_t i = 0; i < files.size(); i++) {
		contents[i].resize(files[i]->second.storedSize);
	}
	std::vector<bool> complete(files.size(), true);
	
	size_t reads = 0;
	for(size_t first = 0, last = 0; first < chunks.size(); first = last) {
		
		// Extend the read over the following chunks while the gaps and the total size stay small
		size_t start = chunks[first].offset;
		size_t end = start + chunks[first].size;
		for(last = first + 1; last < chunks.size(); last++) {
			size_t nextEnd = std::max(end, chunks[last].offset + chunks[last].size);
			if(chunks[last].offset > end + PREFETCH_MAX_GAP || nextEnd - start > PREFETCH_MAX_SPAN) {
				break;
			}
			end = nextEnd;
		}
		
		std::string span(end - start, '\0');
		bool failed;
		{
			ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_FILE_READ, span.size());
			m_handle.seekg(start);
			failed = m_handle.read(span.data(), span.size()).fail();
		}
		reads++;
		if(failed) {
			// The stream was good before: keep it usable for load()
			m_handle.clear();
			LogError << "Error prefetching from " << m_savefile;
		}
		
		for(size_t i = first; i < last; i++) {
			const PrefetchChunk & chunk = chunks[i];
			if(failed) {
				complete[chunk.file] = false;
			} else {
				std::memcpy(contents[chunk.file].data() + chunk.target, span.data() + (chunk.offset - start), chunk.size);
			}
		}
	}
	
	for(size_t i = 0; i < files.size(); i++) {
		if(complete[i]) {
			m_prefetched.emplace(files[i]->first, std::move(contents[i]));
		}
	}
	
	LogInfo << "Prefetched " << m_prefetched.size() << " of " << names.size() << " listed save files with "
	        << reads << " reads";
} catch(const std::bad_alloc &) {
	clearPrefetch();
	LogWarning << "Not enough contiguous memory for save read-ahead; loading blocks directly";
}

void SaveBlock::clearPrefetch() {
	m_prefetched.clear();
}

std::string SaveBlock::peek(std::string_view name) {
	if(m_rewriting) return load(name);
	
	arx_assert_msg(name.find_first_of(BADSAVCHAR) == std::string_view::npos,
	               "bad save filename: \"%s\"", std::string(name).c_str());
	
	auto file = m_files.find(name);
	if(file == m_files.end()) {
		return std::string();
	}
	
	if(auto prefetched = m_prefetched.find(name); prefetched != m_prefetched.end()) {
		return file->second.decodeData(prefetched->second, name);
	}
	
	return file->second.loadData(m_handle, name);
}

#endif // ARX_HAVE_3DS
