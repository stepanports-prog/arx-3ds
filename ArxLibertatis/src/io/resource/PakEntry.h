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

#ifndef ARX_IO_RESOURCE_PAKENTRY_H
#define ARX_IO_RESOURCE_PAKENTRY_H

#include <stddef.h>
#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "Configure.h"

#include "util/Range.h"

namespace res { class path; }

class PakFileHandle;

class PakFile {
	
	std::unique_ptr<PakFile> m_alternative;
	
	#if ARX_HAVE_3DS
	//! Stored bytes read ahead by PakReader::prefetch() and the number of read() calls they still serve
	struct Prefetched {
		std::string data;
		unsigned uses = 0;
	};
	mutable std::unique_ptr<Prefetched> m_prefetched;
	#endif
	
	friend class PakReader;
	friend class PakDirectory;
	
public:
	
	PakFile() = default;
	virtual ~PakFile() = default;
	
	PakFile(const PakFile &) = delete;
	PakFile & operator=(const PakFile &) = delete;
	
	PakFile * alternative() const { return m_alternative.get(); }
	
	[[nodiscard]] virtual std::string read() const = 0;
	
	[[nodiscard]] virtual std::unique_ptr<PakFileHandle> open() const = 0;
	
	//! Is this a plain file in the filesystem, not part of a .pak archive?
	[[nodiscard]] virtual bool isLooseFile() const { return false; }
	
	/*!
	 * Receives the bytes of a file in order, a chunk at a time; returns false to stop reading.
	 * The chunk is only valid during the call.
	 */
	using ChunkSink = std::function<bool(const char * data, size_t size)>;
	
	/*!
	 * Pass the whole file to sink in chunks of at most a few tens of KiB, without holding the whole file (or, for a
	 * compressed file, its stored bytes) in memory: for files much larger than what they are decoded into
	 * (the cinematic bitmaps). Not for the audio thread, like read().
	 * \return true if every byte was passed (sink never returned false) and there was no read error
	 */
	virtual bool readChunks(const ChunkSink & sink) const;
	
	#if ARX_HAVE_3DS
	
	//! Where the stored (possibly compressed) bytes of a file in a .pak archive are
	struct ArchiveLocation {
		std::istream * archive;
		size_t offset;
		size_t size;
	};
	
	/*!
	 * Locate the stored bytes of this file for PakReader::prefetch().
	 * \return a location with archive == nullptr for files that are not in a .pak archive
	 */
	[[nodiscard]] virtual ArchiveLocation archiveLocation() const { return { nullptr, 0, 0 }; }
	
protected:
	
	//! The file is in an archive held in memory: reading it is no SD card read and it is never prefetched
	bool m_inMemoryArchive = false;
	
	/*!
	 * Take the stored bytes that PakReader::prefetch() read ahead, for one read() call.
	 * Only read() uses this, from the main thread like PakReader::prefetch(); file handles never do.
	 * \return false if there are none (left)
	 */
	bool takePrefetched(std::string & data) const;
	
	//! Some stored bytes read ahead by PakReader::prefetch() are still unused
	bool isPrefetched() const { return m_prefetched != nullptr; }
	
	#endif
	
};

class PakDirectory {
	
	template <typename T>
	struct Entry {
		
		const std::string & name;
		T & entry;
		
		operator const std::string &() {
			return name;
		}
		
		operator std::string_view() {
			return name;
		}
		
		operator T &() {
			return entry;
		}
		
	};
	
	// TODO hash maps might be a better fit
	std::map<std::string, std::unique_ptr<PakFile>, std::less<>> m_files;
	std::map<std::string, PakDirectory, std::less<>> m_dirs;
	
	PakDirectory * addDirectory(const res::path & path);
	
	void addFile(std::string && name, std::unique_ptr<PakFile> file);
	void removeFile(std::string_view name);
	//! Undo the last addFile() for this name: restore the file it replaced, if there was one
	void popFile(std::string_view name);
	bool removeDirectory(std::string_view name);
	
	friend class PakReader;
	friend class std::map<std::string, PakDirectory, std::less<>>;
	friend struct std::pair<const std::string, PakDirectory>;
	
public:
	
	PakDirectory() = default;
	~PakDirectory() = default;
	
	PakDirectory(const PakDirectory &) = delete;
	PakDirectory & operator=(const PakDirectory &) = delete;
	
	PakDirectory * getDirectory(const res::path & path);
	
	PakFile * getFile(const res::path & path);
	
	bool hasFile(const res::path & path) {
		return getFile(path) != nullptr;
	}
	
	auto dirs() {
		return util::transform(m_dirs, [](auto & base) {
			return Entry<PakDirectory>{ base.first, base.second };
		});
	}
	
	auto files() {
		return util::transform(m_files, [](auto & base) {
			arx_assert(base.second);
			return Entry<PakFile>{ base.first, *base.second.get() };
		});
	}
	
	bool empty() { return m_dirs.empty() && m_files.empty(); }
	
};

#endif // ARX_IO_RESOURCE_PAKENTRY_H
