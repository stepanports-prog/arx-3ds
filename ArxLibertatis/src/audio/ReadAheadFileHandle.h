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

#ifndef ARX_AUDIO_READAHEADFILEHANDLE_H
#define ARX_AUDIO_READAHEADFILEHANDLE_H

#include <stddef.h>
#include <limits>
#include <memory>
#include <vector>

#include "io/resource/PakReader.h"

namespace audio {

/*!
 * Read-ahead for a sound file on the 3DS (decisions/0007-sound-openal-soft-ctr.md; reading files of up to 64 KiB
 * whole and ambiance files: decisions/0013-load-reads-3ds.md).
 *
 * The codecs and the ambiance parser read a few bytes at a time: an ADPCM block is five reads, four of them one to
 * four bytes long, an ambiance file is read field by field and its names byte by byte. A read of a pak entry seeks
 * the archive's shared stream, which drops the stream's 1 KiB buffer, so each of them became a read from the SD
 * card: hundreds per refill of a streamed sound (speech) or per ambiance file, each a round trip to the FS service,
 * all under the audio lock. Here the reads are served from a buffer refilled with one read of the file.
 * A file of up to 64 KiB (an ambiance file, most samples that are not streamed) is read whole by the first refill.
 * For a larger file (a stream) the buffer grows from 4 KiB (the header of a sample that is only being opened) to
 * 32 KiB; larger reads go straight to the caller. Reads never go past the end of the file: a loose file's
 * std::ifstream would keep its fail bit and refuse the seek back to the start of a looping stream.
 */
class ReadAheadFileHandle final : public PakFileHandle {
	
public:
	
	explicit ReadAheadFileHandle(std::unique_ptr<PakFileHandle> file);
	
	size_t read(void * buf, size_t size) override;
	int seek(Whence whence, int offset) override;
	size_t tell() override;
	
private:
	
	static constexpr size_t WholeFileMax = 64 * 1024;
	static constexpr size_t MinChunk = 4 * 1024;
	static constexpr size_t MaxChunk = 32 * 1024;
	static constexpr size_t UnknownSize = std::numeric_limits<size_t>::max();
	
	bool seekFile(size_t pos);
	size_t readFile(char * buf, size_t size);
	
	std::unique_ptr<PakFileHandle> m_file;
	size_t m_size;           //!< file size, or UnknownSize
	size_t m_filePos;        //!< position of m_file
	size_t m_pos;            //!< position of this handle
	std::vector<char> m_buffer;
	size_t m_bufferStart;    //!< file position of m_buffer[0]
	size_t m_bufferSize;     //!< valid bytes in m_buffer
	size_t m_chunk;          //!< size of the next refill
	
};

} // namespace audio

#endif // ARX_AUDIO_READAHEADFILEHANDLE_H
