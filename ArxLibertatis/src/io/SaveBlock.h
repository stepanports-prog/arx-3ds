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

#ifndef ARX_IO_SAVEBLOCK_H
#define ARX_IO_SAVEBLOCK_H

#include <stddef.h>
#include <memory>
#include <string>
#include <string_view>
#include <map>
#include <set>
#include <vector>

#include "Configure.h"

#include "platform/Platform.h"
#include "io/fs/FilePath.h"
#include "io/fs/FileStream.h"

struct z_stream_s;
namespace io { class BufferedWriteStream; }

/*!
 * Interface to read and write save block files. (used for savegames)
 */
class SaveBlock {
	
private:
	
	struct File {
		
		struct Chunk {
			
			size_t size = 0;
			size_t offset = 0;
			
			constexpr Chunk() = default;
			
			constexpr Chunk(size_t _size, size_t _offset) noexcept : size(_size), offset(_offset) { }
			
		};
		
		typedef std::vector<Chunk> ChunkList;
		
		enum Compression {
			Unknown,
			None,
			ImplodeCrypt,
			Deflate
		};
		
		size_t storedSize = 0;
		size_t uncompressedSize = 0;
		ChunkList chunks;
		Compression comp = Unknown;
		
		const char * compressionName() const;
		
		bool loadOffsets(std::istream & handle, u32 version);
		
		void writeEntry(std::ostream & handle, std::string_view name) const;
		
		std::string loadData(std::istream & handle, std::string_view name) const;
		
		//! Decompress the stored bytes of this file
		std::string decodeData(std::string buffer, std::string_view name) const;
		
	};
	
	typedef std::map<std::string, File, std::less<>> Files; // TODO switch back to std::unordered_map with C++20
	
	fs::path m_savefile;
	fs::fstream m_handle;
	size_t m_totalSize = 0;
	size_t m_usedSize = 0;
	size_t m_chunkCount = 0;
	Files m_files;
	bool m_rewriting = false;
	bool m_rewriteFailed = false;
	Files m_changes;
	std::set<std::string, std::less<>> m_removed;
	fs::path m_stagePath;
	fs::path m_rewritePath;
	fs::ofstream m_stage;
	std::unique_ptr<io::BufferedWriteStream> m_stageWriter;
	std::vector<char> m_stageBuffer;
	size_t m_stageSize = 0;
	bool finishRewrite(std::string_view important);

	
	#if ARX_HAVE_3DS
	std::map<std::string, std::string, std::less<>> m_prefetched; //!< Stored bytes read ahead by prefetch()
	#endif
	
	//! State of the file written by beginSave() / writeSave() / endSave()
	struct PendingSave {
		File * file = nullptr;
		size_t chunk = 0; //!< Chunk of the file being written
		size_t inChunk = 0; //!< Bytes written into it
		size_t stored = 0;
		size_t uncompressed = 0;
		bool appending = false; //!< Past the file's old chunks: chunk is the last one, at the end of the block
		bool failed = false;
	};
	PendingSave m_pending;
	z_stream_s * m_deflate = nullptr;
	std::vector<char> m_deflateOut; //!< Deflate output, kept between files
	
	bool defragment();
	bool loadFileTable();
	void writeFileTable(std::string_view important);
	//! Write stored bytes of the pending file: over its old chunks first, then in a new chunk at the end
	void storePending(const char * data, size_t size);
	//! Move deflate output to the pending file until it needs more input (or, with finish, until the end)
	bool deflatePending(bool finish);
	
public:
	
	explicit SaveBlock(fs::path savefile) noexcept;
	
	/*!
	 * Destructor: this will not finalize the save block.
	 * 
	 * If the SaveBlock vas changed (via save()) and not flushed since, the save fill will be corrupted.
	 */
	~SaveBlock();
	
	SaveBlock(const SaveBlock &) = delete;
	SaveBlock & operator=(const SaveBlock &) = delete;
	
	/*!
	 * Open a save block.
	 * \param writable must be true if the block is going to be changed
	 */
	bool open(bool writable = false);
	bool isOpen() const { return m_handle.is_open(); }
	//! Stage updates sequentially; flush commits a complete new archive. Original stays intact until commit.
	bool beginRewrite();
	//! Discard staged updates, leaving the original working archive usable.
	void abortRewrite();

	
	/*!
	 * Finalize the save block: defragment if needed and write the file table.
	 */
	bool flush(std::string_view important);
	
	/*!
	 * Save a file to the save block.
	 * This only writes the file data and does not add the file to the file table.
	 * Also, it may destroy any previous on-disk file table.
	 * flush() should be called before destructing this SaveBlock instance
	 */
	bool save(std::string && name, const char * data, size_t size);
	bool save(std::string_view name, const char * data, size_t size) {
		return save(std::string(name), data, size);
	}
	bool save(const char * name, const char * data, size_t size) {
		return save(std::string(name), data, size);
	}
	
	/*!
	 * Save a file to the save block in pieces, without the whole file (or its compressed form) in one block of
	 * memory: beginSave(), then writeSave() for its bytes in order, then endSave(). The result is that of save()
	 * with the same bytes. Only one file at a time; nothing else may be done with the block meanwhile. A failed
	 * beginSave() changes nothing (the old file stays as it was).
	 */
	bool beginSave(std::string && name);
	bool writeSave(const char * data, size_t size);
	bool endSave();
	//! End a file left unfinished by an exception: its entry stays consistent, its contents are cut short
	void abortSave();
	
	/*!
	 * Remove a file from the save block.
	 */
	void remove(std::string_view name);
	
	std::string load(std::string_view name);
	bool hasFile(std::string_view name) const;
	
	#if ARX_HAVE_3DS
	
	/*!
	 * Read the listed files with as few reads as possible, for later load() and peek() calls.
	 *
	 * The chunks of the files are sorted by offset, and runs of them with gaps of at most 64 KiB in between
	 * are read with one read each - at most 2 MiB per read and at most 8 MiB of stored file contents per call
	 * (the rest of the list is not prefetched), as in PakReader::prefetch(). A file listed several times is
	 * prefetched once: the next load() takes it, peek() leaves it for a later load().
	 * Files that do not exist, are empty or are larger than one read are skipped.
	 * Whatever an earlier call left unconsumed is dropped first, and so is everything on any change of the
	 * save block: save(), remove(), flush() and open().
	 */
	void prefetch(const std::vector<std::string> & names);
	
	//! Drop prefetched contents that were not consumed.
	void clearPrefetch();
	
	//! Load a file like load(), but leave prefetched contents in place for a later load()
	std::string peek(std::string_view name);
	
	#endif
	
	std::vector<std::string_view> getFiles() const;
	
	/*!
	 * Load a single file from the save block.
	 * 
	 * This is semantically equivalent to, but hopefully faster than:
	 * <pre>
	 *  SaveBlock block(savefile);
	 *  return block.open(false) ? block.load(name, size) : nullptr
	 * </pre>
	 * 
	 * This is optimized for loading the file named in flush().
	 * 
	 * \param savefile the save block to load from
	 * \param name the file to load
	 */
	static std::string load(const fs::path & savefile, std::string_view name);
	
};

#endif // ARX_IO_SAVEBLOCK_H
