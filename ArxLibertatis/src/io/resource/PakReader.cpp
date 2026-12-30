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

#include "io/resource/PakReader.h"

#include <cstring>
#include <algorithm>
#include <functional>
#include <iomanip>
#include <ios>
#include <optional>
#include <new>
#include <streambuf>
#include <unordered_map>
#include <utility>
#include <vector>

#include <boost/algorithm/string/predicate.hpp>

#include "io/log/Logger.h"
#include "io/Blast.h"
#include "io/resource/PakEntry.h"
#include "io/resource/SpanPrefetch.h"
#include "io/fs/FilePath.h"
#include "io/fs/Filesystem.h"
#include "io/fs/FileStream.h"

#include "platform/LoadTrace.h"

#include "util/String.h"

namespace {

const size_t PAK_READ_BUF_SIZE = 1024;

#if ARX_HAVE_3DS
//! ARX_LOAD_TRACE_SCOPE(var, CTR_LOAD_PAK_READ, units) for a whole-file read, except from archives held in memory
class PakReadTrace {
	
	std::optional<platform::LoadTraceScope> m_scope;
	
public:
	
	PakReadTrace(bool inMemory, size_t units) {
		if(!inMemory) {
			m_scope.emplace(CTR_LOAD_PAK_READ, units);
		}
	}
	
};
#endif

PakReader::ReleaseType guessReleaseType(u32 first_bytes) {
	switch(first_bytes) {
		case 0x46515641:
			return PakReader::FullGame;
		case 0x4149534E:
			return PakReader::Demo;
		default:
			return PakReader::Unknown;
	}
}

void pakDecrypt(char * fat, size_t fat_size, PakReader::ReleaseType keyId) {
	
	static const char PAK_KEY_DEMO[] = "NSIARKPRQPHBTE50GRIH3AYXJP2AMF3FCEYAVQO5Q"
		"GA0JGIIH2AYXKVOA1VOGGU5GSQKKYEOIAQG1XRX0J4F5OEAEFI4DD3LL45VJTVOA1VOGGUKE50GRI";
	static const char PAK_KEY_FULL[] = "AVQF3FCKE50GRIAYXJP2AMEYO5QGA0JGIIH2NHBTV"
		"OA1VOGGU5H3GSSIARKPRQPQKKYEOIAQG1XRX0J4F5OEAEFI4DD3LL45VJTVOA1VOGGUKE50GRIAYX";
	
	const char * key;
	size_t keysize;
	if(keyId == PakReader::FullGame) {
		key = PAK_KEY_FULL, keysize = std::size(PAK_KEY_FULL) - 1;
	} else {
		key = PAK_KEY_DEMO, keysize = std::size(PAK_KEY_DEMO) - 1;
	}
	
	for(size_t i = 0, ki = 0; i < fat_size; i++, ki = (ki + 1) % keysize) {
		fat[i] ^= key[ki];
	}
	
}

/*! Uncompressed file in a .pak file archive. */
class UncompressedFile : public PakFile {
	
	std::istream & m_archive;
	size_t m_offset;
	size_t m_size;
	
public:
	
	explicit UncompressedFile(std::istream * archive, size_t offset, size_t size)
		: m_archive(*archive), m_offset(offset), m_size(size) { }
	
	std::string read() const override;
	
	std::unique_ptr<PakFileHandle> open() const override;
	
	bool readChunks(const ChunkSink & sink) const override;
	
	#if ARX_HAVE_3DS
	ArchiveLocation archiveLocation() const override { return { &m_archive, m_offset, m_size }; }
	#endif
	
	friend class UncompressedFileHandle;
	
};

class UncompressedFileHandle : public PakFileHandle {
	
	const UncompressedFile & m_file;
	size_t m_offset;
	
public:
	
	explicit UncompressedFileHandle(const UncompressedFile * file)
		: m_file(*file), m_offset(0) { }
	
	size_t read(void * buf, size_t size) override;
	
	int seek(Whence whence, int offset) override;
	
	size_t tell() override;
	
};

std::string UncompressedFile::read() const {
	
	#if ARX_HAVE_3DS
	// Read ahead by PakReader::prefetch(): no archive read, so none is counted
	if(std::string prefetched; takePrefetched(prefetched)) {
		return prefetched;
	}
	
	PakReadTrace trace(m_inMemoryArchive, m_size);
	#endif
	
	m_archive.seekg(m_offset);
	
	std::string buffer;
	
	buffer.resize(m_size);
	fs::read(m_archive, buffer.data(), m_size);
	if(m_archive.fail()) {
		LogError << "Error reading from PAK archive";
		buffer.clear();
	}
	
	m_archive.clear();
	
	return buffer;
}

std::unique_ptr<PakFileHandle> UncompressedFile::open() const {
	return std::make_unique<UncompressedFileHandle>(this);
}

size_t UncompressedFileHandle::read(void * buf, size_t size) {
	
	if(m_offset >= m_file.m_size) {
		return 0;
	}
	
	ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_PAK_READ, 0);
	
	m_file.m_archive.seekg(m_file.m_offset + m_offset);
	
	fs::read(m_file.m_archive, buf, std::min(size, m_file.m_size - m_offset));
	
	size_t nread = m_file.m_archive.gcount();
	ARX_LOAD_TRACE_SET_UNITS(trace, nread);
	m_offset += nread;
	
	m_file.m_archive.clear();
	
	return nread;
}

int UncompressedFileHandle::seek(Whence whence, int offset) {
	
	size_t base;
	switch(whence) {
		case SeekSet: base = 0; break;
		case SeekEnd: base = m_file.m_size; break;
		case SeekCur: base = m_offset; break;
		default: return -1;
	}
	
	if(int(base) + offset < 0) {
		return -1;
	}
	
	m_offset = int(base) + offset;
	
	return m_offset;
}

size_t UncompressedFileHandle::tell() {
	return m_offset;
}

/*! Compressed file in a .pak file archive. */
class CompressedFile : public PakFile {
	
	std::istream & m_archive;
	size_t m_offset;
	size_t m_storedSize;
	size_t m_uncompressedSize;
	
public:
	
	explicit CompressedFile(std::istream * archive, size_t offset, size_t size, size_t storedSize)
		:  m_archive(*archive), m_offset(offset), m_storedSize(storedSize), m_uncompressedSize(size) { }
	
	std::string read() const override;
	
	std::unique_ptr<PakFileHandle> open() const override;
	
	bool readChunks(const ChunkSink & sink) const override;
	
	#if ARX_HAVE_3DS
	ArchiveLocation archiveLocation() const override { return { &m_archive, m_offset, m_storedSize }; }
	#endif
	
	friend class CompressedFileHandle;
	
};

class CompressedFileHandle : public PakFileHandle {
	
	const CompressedFile & m_file;
	size_t m_offset;
	
public:
	
	explicit CompressedFileHandle(const CompressedFile * file)
		: m_file(*file), m_offset(0) { }
	
	size_t read(void * buf, size_t size) override;
	
	int seek(Whence whence, int offset) override;
	
	size_t tell() override;
	
};

struct BlastFileInBuffer {
	
	std::istream & file;
	size_t remaining;
	
	unsigned char readbuf[PAK_READ_BUF_SIZE];
	
	BlastFileInBuffer(const BlastFileInBuffer &) = delete;
	BlastFileInBuffer & operator=(const BlastFileInBuffer &) = delete;
	
	explicit BlastFileInBuffer(std::istream * f, size_t count)
		: file(*f), remaining(count) { }
	
};

size_t blastInFile(void * Param, const unsigned char ** buf) {
	
	BlastFileInBuffer * p = static_cast<BlastFileInBuffer *>(Param);
	
	*buf = p->readbuf;
	
	size_t count = std::min(p->remaining, std::size(p->readbuf));
	p->remaining -= count;
	
	// Nested in the inflate scope of CompressedFileHandle::read, which reads while it decompresses
	ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_PAK_READ, count);
	
	return fs::read(p->file, p->readbuf, count).gcount();
}

std::string CompressedFile::read() const {
	
	std::string buffer;
	
	#if ARX_HAVE_3DS
	// Read ahead by PakReader::prefetch(): no archive read, so none is counted
	const bool prefetched = takePrefetched(buffer);
	#else
	const bool prefetched = false;
	#endif
	
	if(!prefetched) {
		#if ARX_HAVE_3DS
		PakReadTrace trace(m_inMemoryArchive, m_storedSize);
		#endif
		
		m_archive.seekg(m_offset);
		
		buffer.resize(m_storedSize);
		fs::read(m_archive, buffer.data(), m_storedSize);
		if(m_archive.fail()) {
			LogError << "Error reading from PAK archive";
			buffer.clear();
		}
		
		m_archive.clear();
	}
	
	if(buffer.empty()) {
		return buffer;
	}
	
	ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_PAK_INFLATE, m_uncompressedSize);
	
	return blast(buffer, m_uncompressedSize);
}

std::unique_ptr<PakFileHandle> CompressedFile::open() const {
	return std::make_unique<CompressedFileHandle>(this);
}

struct BlastMemOutBufferOffset {
	char * buf;
	size_t currentOffset;
	size_t startOffset;
	size_t endOffset;
};

int blastOutMemOffset(void * Param, unsigned char * buf, size_t len) {
	
	BlastMemOutBufferOffset * p = static_cast<BlastMemOutBufferOffset *>(Param);
	
	arx_assert(p->currentOffset <= p->endOffset);
	
	if(p->currentOffset == p->endOffset) {
		return 1;
	}
	
	if(p->currentOffset < p->startOffset) {
		size_t toStart = p->startOffset - p->currentOffset;
		if(len <= toStart) {
			p->currentOffset += len;
			return 0;
		} else {
			p->currentOffset = p->startOffset;
			buf += toStart;
			len -= toStart;
		}
	}
	
	size_t toCopy = std::min(len, p->endOffset - p->currentOffset);
	
	arx_assert(toCopy != 0);
	
	memcpy(p->buf, buf, toCopy);
	
	p->currentOffset += toCopy;
	p->buf += toCopy;
	
	return 0;
}

size_t CompressedFileHandle::read(void * buf, size_t size) {
	
	if(m_offset >= m_file.m_uncompressedSize) {
		return 0;
	}
	
	if(size < m_file.m_uncompressedSize || m_offset != 0) {
		LogWarning << "Partially reading a compressed file - inefficient: size=" << size
		           << " offset=" << m_offset << " total=" << m_file.m_uncompressedSize;
	}
	
	// The reads from the archive happen inside blast() (blastInFile) and are timed apart
	ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_PAK_INFLATE, 0);
	
	m_file.m_archive.seekg(m_file.m_offset);
	
	BlastFileInBuffer in(&m_file.m_archive, m_file.m_storedSize);
	BlastMemOutBufferOffset out;
	
	out.buf = reinterpret_cast<char *>(buf);
	out.currentOffset = 0;
	out.startOffset = m_offset;
	out.endOffset = std::min(m_offset + size, m_file.m_uncompressedSize);
	
	if(out.endOffset <= out.startOffset) {
		return 0;
	}
	
	// TODO this is really inefficient
	int r = ::blast(blastInFile, &in, blastOutMemOffset, &out);
	if(r && (r != 1 || (size == m_file.m_uncompressedSize && m_offset == 0))) {
		LogError << "PakReader::fRead: blast error " << r << " outSize=" << m_file.m_uncompressedSize;
		return 0;
	}
	
	size = out.currentOffset - out.startOffset;
	ARX_LOAD_TRACE_SET_UNITS(trace, size);
	
	m_offset += size;
	
	m_file.m_archive.clear();
	
	return size;
}

int CompressedFileHandle::seek(Whence whence, int offset) {
	
	size_t base;
	switch(whence) {
		case SeekSet: base = 0; break;
		case SeekEnd: base = m_file.m_uncompressedSize; break;
		case SeekCur: base = m_offset; break;
		default: return -1;
	}
	
	if(int(base) + offset < 0) {
		return -1;
	}
	
	m_offset = int(base) + offset;
	
	return m_offset;
}

size_t CompressedFileHandle::tell() {
	return m_offset;
}

//! Chunk size of PakFile::readChunks: few SD card reads (each costs ~1 ms on the 3DS) for little memory
const size_t PAK_CHUNK_SIZE = 64 * 1024;

bool UncompressedFile::readChunks(const ChunkSink & sink) const {
	
	#if ARX_HAVE_3DS
	if(isPrefetched()) {
		// The bytes are in memory already, and read() keeps the count of the uses of the prefetch right
		return PakFile::readChunks(sink);
	}
	#endif
	
	std::vector<char> chunk(std::min(m_size, PAK_CHUNK_SIZE));
	bool complete = true;
	for(size_t done = 0; done < m_size && complete; ) {
		size_t count = std::min(chunk.size(), m_size - done);
		{
			#if ARX_HAVE_3DS
			PakReadTrace trace(m_inMemoryArchive, count);
			#endif
			m_archive.seekg(m_offset + done);
			fs::read(m_archive, chunk.data(), count);
		}
		if(m_archive.fail()) {
			LogError << "Error reading from PAK archive";
			complete = false;
			break;
		}
		done += count;
		complete = sink(chunk.data(), count);
	}
	
	m_archive.clear();
	
	return complete;
}

//! blast() input for CompressedFile::readChunks: the stored bytes in chunks from the archive
struct BlastChunkIn {
	
	std::istream & archive;
	size_t offset;
	size_t remaining;
	std::vector<unsigned char> buffer;
	[[maybe_unused]] bool inMemory;
	
	BlastChunkIn(std::istream & file, size_t start, size_t size, bool inMemoryArchive)
		: archive(file), offset(start), remaining(size), buffer(std::min(size, PAK_CHUNK_SIZE))
		, inMemory(inMemoryArchive)
	{ }
	
};

size_t blastInChunks(void * param, const unsigned char ** buf) {
	
	BlastChunkIn * in = static_cast<BlastChunkIn *>(param);
	
	size_t count = std::min(in->remaining, in->buffer.size());
	if(count == 0) {
		return 0;
	}
	
	// Nested in the inflate scope of CompressedFile::readChunks, which reads while it decompresses
	#if ARX_HAVE_3DS
	PakReadTrace trace(in->inMemory, count);
	#endif
	
	in->archive.seekg(in->offset);
	size_t nread = size_t(fs::read(in->archive, in->buffer.data(), count).gcount());
	in->offset += nread;
	in->remaining -= nread;
	
	*buf = in->buffer.data();
	return nread;
}

//! blast() output for CompressedFile::readChunks
struct BlastChunkOut {
	const PakFile::ChunkSink & sink;
	size_t bytes;
};

int blastOutSink(void * param, unsigned char * buf, size_t len) {
	BlastChunkOut * out = static_cast<BlastChunkOut *>(param);
	out->bytes += len;
	return out->sink(reinterpret_cast<const char *>(buf), len) ? 0 : 1;
}

bool CompressedFile::readChunks(const ChunkSink & sink) const {
	
	#if ARX_HAVE_3DS
	if(isPrefetched()) {
		return PakFile::readChunks(sink);
	}
	#endif
	
	#if ARX_HAVE_3DS
	BlastChunkIn in(m_archive, m_offset, m_storedSize, m_inMemoryArchive);
	#else
	BlastChunkIn in(m_archive, m_offset, m_storedSize, false);
	#endif
	
	BlastResult result;
	{
		// The reads from the archive happen inside blast() (blastInChunks) and are timed apart, as is what the sink
		// does with a decode scope of its own; the units are the bytes out, as for read()
		ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_PAK_INFLATE, 0);
		BlastChunkOut out = { sink, 0 };
		result = ::blast(blastInChunks, &in, blastOutSink, &out);
		ARX_LOAD_TRACE_SET_UNITS(trace, out.bytes);
	}
	
	m_archive.clear();
	
	if(result == BLAST_OUTPUT_ERROR) {
		return false; // stopped by the sink
	}
	if(result != BLAST_SUCCESS) {
		LogError << "PakReader::readChunks: blast error " << int(result) << " outSize=" << m_uncompressedSize;
		return false;
	}
	
	return true;
}

/*! Plain file not in a .pak file archive. */
class PlainFile : public PakFile {
	
	fs::path m_path;
	
public:
	
	explicit PlainFile(fs::path path) : m_path(std::move(path)) { }
	
	std::string read() const override;
	
	std::unique_ptr<PakFileHandle> open() const override;
	
	bool isLooseFile() const override { return true; }
	
};

class PlainFileHandle : public PakFileHandle {
	
	fs::ifstream ifs;
	
public:
	
	explicit  PlainFileHandle(const fs::path & path)
		: ifs(path, fs::fstream::in | fs::fstream::binary)
	{ }
	
	size_t read(void * buf, size_t size) override;
	
	int seek(Whence whence, int offset) override;
	
	size_t tell() override;
	
};

std::string PlainFile::read() const {
	ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_FILE_READ, 0);
	std::string buffer = fs::read(m_path);
	ARX_LOAD_TRACE_SET_UNITS(trace, buffer.size());
	return buffer;
}

std::unique_ptr<PakFileHandle> PlainFile::open() const {
	return std::make_unique<PlainFileHandle>(m_path);
}

size_t PlainFileHandle::read(void * buf, size_t size) {
	ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_FILE_READ, 0);
	size_t nread = fs::read(ifs, buf, size).gcount();
	ARX_LOAD_TRACE_SET_UNITS(trace, nread);
	return nread;
}

std::ios_base::seekdir arxToStlSeekOrigin(Whence whence) {
	switch(whence) {
		case SeekSet: return std::ios_base::beg;
		case SeekCur: return std::ios_base::cur;
		case SeekEnd: return std::ios_base::end;
	}
	arx_unreachable();
}

int PlainFileHandle::seek(Whence whence, int offset) {
	return ifs.seekg(offset, arxToStlSeekOrigin(whence)).tellg();
}

size_t PlainFileHandle::tell() {
	return ifs.tellg();
}

#if ARX_HAVE_3DS

/*!
 * Archives up to this size are read into memory with one read when they are added and never read from
 * the SD card again: data2.pak with all the scripts (thousands of entries of a few hundred bytes, 2.2 MB)
 * and the loc*.pak files (0.2 MB each).
 */
const u64 PAK_MEMORY_MAX_SIZE = 4 * 1024 * 1024;

//! Read-only stream buffer over an archive held in memory
class MemoryStreamBuf final : public std::streambuf {
	
	std::vector<char> m_data;
	
public:
	
	explicit MemoryStreamBuf(std::vector<char> && data) : m_data(std::move(data)) {
		setg(m_data.data(), m_data.data(), m_data.data() + m_data.size());
	}
	
protected:
	
	pos_type seekoff(off_type off, std::ios_base::seekdir dir, std::ios_base::openmode which) override {
		
		off_type base;
		if(dir == std::ios_base::beg) {
			base = 0;
		} else if(dir == std::ios_base::cur) {
			base = gptr() - eback();
		} else if(dir == std::ios_base::end) {
			base = egptr() - eback();
		} else {
			return pos_type(off_type(-1));
		}
		
		off_type pos = base + off;
		if(!(which & std::ios_base::in) || pos < 0 || pos > egptr() - eback()) {
			return pos_type(off_type(-1));
		}
		
		setg(eback(), eback() + pos, egptr());
		
		return pos_type(pos);
	}
	
	pos_type seekpos(pos_type pos, std::ios_base::openmode which) override {
		return seekoff(off_type(pos), std::ios_base::beg, which);
	}
	
};

//! Input stream over an archive held in memory, owning the data
class MemoryStream final : public std::istream {
	
	MemoryStreamBuf m_buffer;
	
public:
	
	explicit MemoryStream(std::vector<char> && data)
		: std::istream(nullptr)
		, m_buffer(std::move(data))
	{
		rdbuf(&m_buffer);
	}
	
};

/*!
 * Read a small archive into memory with a single read.
 * \return a stream over the archive in memory, or nullptr to keep reading it from the file
 */
std::istream * readArchiveToMemory(const fs::path & pakfile, std::istream & file) {
	
	u64 size = fs::file_size(pakfile);
	if(size == u64(-1) || size == 0 || size > PAK_MEMORY_MAX_SIZE) {
		return nullptr;
	}
	
	std::vector<char> data(size_t(size), '\0');
	{
		ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_PAK_READ, data.size());
		fs::read(file, data.data(), data.size());
	}
	if(file.fail()) {
		LogWarning << pakfile << ": error reading the archive into memory, reading it from the file instead";
		file.clear();
		file.seekg(0);
		return nullptr;
	}
	
	LogInfo << pakfile << ": held in memory (" << data.size() << " bytes)";
	
	return new MemoryStream(std::move(data));
}

struct PrefetchItem {
	PakFile * file;
	PakFile::ArchiveLocation location;
	unsigned uses;
};

//! Sort the indices of prefetch items by archive and offset
void sortPrefetchItems(const std::vector<PrefetchItem> & items, std::vector<size_t> & order) {
	std::sort(order.begin(), order.end(), [&items](size_t a, size_t b) {
		const PakFile::ArchiveLocation & first = items[a].location;
		const PakFile::ArchiveLocation & second = items[b].location;
		if(first.archive != second.archive) {
			return std::less<const std::istream *>()(first.archive, second.archive);
		}
		return first.offset < second.offset;
	});
}

/*!
 * Extend the span that starts with order[first] over the following files while the gaps and the
 * total size stay small.
 * \return the end of the span in order (exclusive), end is set to the archive offset after its last byte
 */
size_t getPrefetchSpan(const std::vector<PrefetchItem> & items, const std::vector<size_t> & order,
                       size_t first, size_t & end) {
	
	const PakFile::ArchiveLocation & start = items[order[first]].location;
	end = start.offset + start.size;
	
	size_t last = first + 1;
	for(; last < order.size(); last++) {
		const PakFile::ArchiveLocation & next = items[order[last]].location;
		size_t nextEnd = std::max(end, next.offset + next.size);
		if(next.archive != start.archive || next.offset > end + PREFETCH_MAX_GAP
		   || nextEnd - start.offset > PREFETCH_MAX_SPAN) {
			break;
		}
		end = nextEnd;
	}
	
	return last;
}

//! A file alone in its span and used once: read() reads it with one read just the same
bool isPrefetchUseless(const std::vector<PrefetchItem> & items, const std::vector<size_t> & order,
                       size_t first, size_t last) {
	return last == first + 1 && items[order[first]].uses == 1;
}

#endif // ARX_HAVE_3DS

} // anonymous namespace

bool PakFile::readChunks(const ChunkSink & sink) const {
	std::string buffer = read();
	return !buffer.empty() && sink(buffer.data(), buffer.size());
}


PakReader::~PakReader() {
	clear();
}

bool PakReader::addArchive(const fs::path & pakfile, const PakFilter * filter) {
	
	fs::ifstream * fileStream = new fs::ifstream(pakfile, fs::fstream::in | fs::fstream::binary);
	
	if(!fileStream->is_open()) {
		delete fileStream;
		return false;
	}
	
	std::istream * ifs = fileStream;
	
	#if ARX_HAVE_3DS
	bool inMemory = false;
	if(std::istream * memory = readArchiveToMemory(pakfile, *fileStream)) {
		delete fileStream;
		ifs = memory;
		inMemory = true;
	}
	#endif
	
	// Read fat location and size.
	u32 fat_offset;
	u32 fat_size;
	
	if(fs::read(*ifs, fat_offset).fail()) {
		LogError << pakfile << ": error reading FAT offset";
		delete ifs;
		return false;
	}
	if(ifs->seekg(fat_offset).fail()) {
		LogError << pakfile << ": error seeking to FAT offset " << fat_offset;
		delete ifs;
		return false;
	}
	if(fs::read(*ifs, fat_size).fail()) {
		LogError << pakfile << ": error reading FAT size at offset " << fat_offset;
		delete ifs;
		return false;
	}
	
	// Read the whole FAT.
	std::vector<char> fat(fat_size);
	if(ifs->read(fat.data(), fat_size).fail()) {
		LogError << pakfile << ": error reading FAT at " << fat_offset
		         << " with size " << fat_size;
		delete ifs;
		return false;
	}
	
	// Decrypt the FAT.
	ReleaseType key = guessReleaseType(*reinterpret_cast<const u32 *>(fat.data()));
	if(key != Unknown) {
		pakDecrypt(fat.data(), fat_size, key);
	} else {
		LogWarning << pakfile << ": unknown PAK key ID 0x" << std::hex << std::setfill('0')
		           << std::setw(8) << *reinterpret_cast<u32 *>(fat.data()) << ", assuming no key";
	}
	release |= key;
	
	util::md5::checksum checksum = util::md5::compute(fat.data(), fat_size);
	if(!empty()) {
		m_checksum = util::md5::checksum();
	} else {
		m_checksum = checksum;
	}
	
	const std::vector<std::string_view> * filters = nullptr;
	if(filter) {
		if(auto it = filter->find(checksum); it != filter->end()) {
			filters = &it->second;
		}
	}
	
	char * pos = fat.data();
	
	paks.push_back(ifs);
	
	while(fat_size) {
		
		char * dirname = util::safeGetString(pos, fat_size);
		if(!dirname) {
			LogError << pakfile << ": error reading directory name from FAT, wrong key?";
			return false;
		}
		
		PakDirectory * dir = nullptr;
		res::path dirpath = res::path::load(dirname);
		bool filtered = false;
		if(filters) {
			for(std::string_view exclude : *filters) {
				if(boost::starts_with(dirpath.string(), exclude)
				   && (dirpath.string().length() == exclude.length() || dirpath.string()[exclude.length()] == '/')) {
					LogInfo << pakfile << ": ignoring " << dirpath;
					filtered = true;
					break;
				}
			}
		}
		if(!filtered) {
			dir = addDirectory(dirpath);
		}
		
		u32 nfiles;
		if(!util::safeGet(nfiles, pos, fat_size)) {
			LogError << pakfile << ": error reading file count from FAT, wrong key?";
			return false;
		}
		
		while(nfiles--) {
			
			char * filename =  util::safeGetString(pos, fat_size);
			if(!filename) {
				LogError << pakfile << ": error reading file name from FAT, wrong key?";
				return false;
			}
			
			u32 offset;
			u32 flags;
			u32 uncompressedSize;
			u32 size;
			if(!util::safeGet(offset, pos, fat_size) || !util::safeGet(flags, pos, fat_size)
			   || !util::safeGet(uncompressedSize, pos, fat_size)
				 || !util::safeGet(size, pos, fat_size)) {
				LogError << pakfile << ": error reading file attributes from FAT, wrong key?";
				return false;
			}
			
			if(!dir) {
				continue;
			}
			
			const u32 PAK_FILE_COMPRESSED = 1;
			std::unique_ptr<PakFile> file;
			if((flags & PAK_FILE_COMPRESSED) && size != 0) {
				file = std::make_unique<CompressedFile>(ifs, offset, uncompressedSize, size);
			} else {
				file = std::make_unique<UncompressedFile>(ifs, offset, size);
			}
			#if ARX_HAVE_3DS
			file->m_inMemoryArchive = inMemory;
			#endif
			
			dir->addFile(util::toLowercase(filename), std::move(file));
		}
		
	}
	
	LogInfo << "Loaded PAK " << pakfile;
	return true;
	
}

void PakReader::clear() {
	
	release = 0;
	
	#if ARX_HAVE_3DS
	// Before the entries that hold the prefetched contents go away
	clearPrefetch();
	#endif
	
	m_files.clear();
	m_dirs.clear();
	m_layerFiles.clear();
	m_layerDirs.clear();
	
	for(std::istream * is : paks) {
		delete is;
	}
}

std::string PakReader::read(const res::path & name) {
	
	PakFile * f = getFile(name);
	if(!f) {
		return std::string();
	}
	
	return f->read();
}

std::unique_ptr<PakFileHandle> PakReader::open(const res::path & name) {
	
	PakFile * f = getFile(name);
	if(!f) {
		return { };
	}
	
	return f->open();
}

bool PakReader::addFiles(const fs::path & path, const res::path & mount) {
	
	m_checksum = util::md5::checksum();
	
	fs::FileType type = fs::get_type(path);
	
	if(type == fs::Directory) {
		
		bool ret = addFiles(addDirectory(mount), path);
		
		if(ret) {
			release |= External;
			LogInfo << "Added dir " << path;
		}
		
		return ret;
		
	} else if(type == fs::RegularFile && !mount.empty()) {
		
		PakDirectory * dir = addDirectory(mount.parent());
		
		return addFile(dir, path, std::string(mount.filename()));
		
	}
	
	return false;
}

bool PakReader::addLayerFiles(const fs::path & path, const std::string & mount) {
	
	if(fs::get_type(path) != fs::Directory) {
		return false;
	}
	
	#if ARX_HAVE_3DS
	// A prefetched entry might get replaced
	clearPrefetch();
	#endif
	
	addLayerDirectory(this, mount, res::path(mount), path);
	LogInfo << "Added layer dir " << path;
	
	return true;
}

void PakReader::addLayerDirectory(PakDirectory * parent, const std::string & name, const res::path & dirpath,
                                  const fs::path & path) {
	
	if(parent->m_dirs.find(name) == parent->m_dirs.end()) {
		m_layerDirs.push_back(dirpath);
	}
	PakDirectory * dir = &parent->m_dirs[name];
	
	for(fs::directory_iterator it(path); !it.end(); ++it) {
		
		std::string entryName = it.name();
		
		if(entryName.empty() || entryName[0] == '.') {
			// Ignore
			continue;
		}
		
		fs::path entry = path / entryName;
		
		util::makeLowercase(entryName);
		
		fs::FileType type = it.type();
		
		if(type == fs::Directory) {
			addLayerDirectory(dir, entryName, dirpath / entryName, entry);
		} else if(type == fs::RegularFile) {
			m_layerFiles.push_back(dirpath / entryName);
			addFile(dir, std::move(entry), std::move(entryName));
		}
		
	}
	
}

void PakReader::removeLayer() {
	
	#if ARX_HAVE_3DS
	// The removed entries might hold prefetched contents
	clearPrefetch();
	#endif
	
	// In reverse order, so that files added more than once unwind to the original entry
	for(auto it = m_layerFiles.rbegin(); it != m_layerFiles.rend(); ++it) {
		if(PakDirectory * dir = getDirectory(it->parent())) {
			dir->popFile(it->filename());
		}
	}
	m_layerFiles.clear();
	
	for(auto it = m_layerDirs.rbegin(); it != m_layerDirs.rend(); ++it) {
		removeDirectory(*it);
	}
	m_layerDirs.clear();
	
}

void PakReader::removeFile(const res::path & file) {
	
	#if ARX_HAVE_3DS
	// The removed entry might hold prefetched contents
	clearPrefetch();
	#endif
	
	PakDirectory * dir = getDirectory(file.parent());
	if(dir) {
		dir->removeFile(file.filename());
	}
}

bool PakReader::removeDirectory(const res::path & name) {
	
	PakDirectory * pdir = getDirectory(name.parent());
	if(pdir) {
		return pdir->removeDirectory(name.filename());
	} else {
		return true;
	}
}

bool PakReader::addFile(PakDirectory * dir, fs::path path, std::string name) {
	
	if(name.empty()) {
		return false;
	}
	
	dir->addFile(std::move(name), std::make_unique<PlainFile>(std::move(path)));
	return true;
}

bool PakReader::addFiles(PakDirectory * dir, const fs::path & path) {
	
	bool ret = true;
	
	for(fs::directory_iterator it(path); !it.end(); ++it) {
		
		std::string name = it.name();
		
		if(name.empty() || name[0] == '.') {
			// Ignore
			continue;
		}
		
		fs::path entry = path / name;
		
		util::makeLowercase(name);
		
		fs::FileType type = it.type();
		
		if(type == fs::Directory) {
			ret &= addFiles(dir->addDirectory(std::move(name)), entry);
		} else if(type == fs::RegularFile) {
			ret &= addFile(dir, std::move(entry), std::move(name));
		}
		
	}
	
	return ret;
}

#if ARX_HAVE_3DS

void PakReader::prefetch(const std::vector<res::path> & files) try {
	
	clearPrefetch();
	
	// Every file that can be prefetched once, in list order, with the number of times it is listed
	std::vector<PrefetchItem> items;
	std::unordered_map<const PakFile *, size_t> itemIndex;
	for(const res::path & path : files) {
		
		PakFile * file = getFile(path);
		if(!file) {
			continue;
		}
		
		if(auto it = itemIndex.find(file); it != itemIndex.end()) {
			items[it->second].uses++;
			continue;
		}
		
		PakFile::ArchiveLocation location = file->archiveLocation();
		if(!location.archive || file->m_inMemoryArchive || location.size == 0 || location.size > PREFETCH_MAX_SPAN) {
			continue;
		}
		
		itemIndex.emplace(file, items.size());
		items.push_back({ file, location, 1 });
	}
	
	// Leave out the files that prefetching would not save a read for, so they do not use up the budget
	std::vector<size_t> order(items.size());
	for(size_t i = 0; i < order.size(); i++) {
		order[i] = i;
	}
	sortPrefetchItems(items, order);
	std::vector<bool> useful(items.size(), false);
	for(size_t first = 0, last = 0; first < order.size(); first = last) {
		size_t end;
		last = getPrefetchSpan(items, order, first, end);
		if(!isPrefetchUseless(items, order, first, last)) {
			for(size_t i = first; i < last; i++) {
				useful[order[i]] = true;
			}
		}
	}
	
	// Pick the useful files in list order until the budget is spent, the rest of the list is not prefetched
	order.clear();
	size_t total = 0;
	for(size_t i = 0; i < items.size(); i++) {
		if(!useful[i]) {
			continue;
		}
		if(total + items[i].location.size > PREFETCH_MAX_TOTAL) {
			break;
		}
		total += items[i].location.size;
		order.push_back(i);
	}
	sortPrefetchItems(items, order);
	
	size_t reads = 0;
	size_t kept = 0;
	for(size_t first = 0, last = 0; first < order.size(); first = last) {
		
		size_t end;
		last = getPrefetchSpan(items, order, first, end);
		if(isPrefetchUseless(items, order, first, last)) {
			// Its neighbours did not fit into the budget
			continue;
		}
		
		std::istream & archive = *items[order[first]].location.archive;
		size_t start = items[order[first]].location.offset;
		// A reused string can double its capacity past PREFETCH_MAX_SPAN on a fragmented heap.
		// Each span has its exact size and releases its storage before the next read.
		std::string span(end - start, '\0');
		bool failed;
		{
			ARX_LOAD_TRACE_SCOPE(trace, CTR_LOAD_PAK_READ, span.size());
			archive.seekg(start);
			failed = fs::read(archive, span.data(), span.size()).fail();
			archive.clear();
		}
		reads++;
		if(failed) {
			LogError << "Error prefetching from PAK archive";
			continue;
		}
		
		for(size_t i = first; i < last; i++) {
			const PrefetchItem & item = items[order[i]];
			auto prefetched = std::make_unique<PakFile::Prefetched>();
			prefetched->data.assign(span, item.location.offset - start, item.location.size);
			prefetched->uses = item.uses;
			m_prefetchedFiles.push_back(item.file);
			item.file->m_prefetched = std::move(prefetched);
			kept++;
		}
	}
	
	LogInfo << "Prefetched " << kept << " of " << files.size() << " listed files with " << reads << " reads";
} catch(const std::bad_alloc &) {
	// Read-ahead is optional. A refused cache allocation must not abort loading the actual scene.
	clearPrefetch();
	LogWarning << "Not enough contiguous memory for PAK read-ahead; loading files directly";
}

void PakReader::clearPrefetch() {
	
	for(PakFile * file : m_prefetchedFiles) {
		file->m_prefetched.reset();
	}
	
	m_prefetchedFiles.clear();
}

#endif // ARX_HAVE_3DS

PakReader * g_resources;
