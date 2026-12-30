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

#ifndef ARX_IO_RESOURCE_PAKREADER_H
#define ARX_IO_RESOURCE_PAKREADER_H

#include <istream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Configure.h"

#include "io/resource/PakEntry.h"
#include "io/resource/ResourcePath.h"
#include "util/Flags.h"
#include "util/MD5.h"

namespace fs { class path; }

enum Whence {
	SeekSet,
	SeekCur,
	SeekEnd
};

class PakFileHandle {
	
public:
	
	PakFileHandle(const PakFileHandle &) = delete;
	PakFileHandle & operator=(const PakFileHandle &) = delete;
	
	PakFileHandle() = default;
	
	virtual size_t read(void * buf, size_t size) = 0;
	
	virtual int seek(Whence whence, int offset) = 0;
	
	virtual size_t tell() = 0;
	
	virtual ~PakFileHandle() = default;
	
};

typedef std::map<util::md5::checksum, std::vector<std::string_view>> PakFilter;

class PakReader : public PakDirectory {
	
public:
	
	enum ReleaseType {
		Demo     = 1 << 0,
		FullGame = 1 << 1,
		Unknown  = 1 << 2,
		External = 1 << 3
	};
	DECLARE_FLAGS(ReleaseType, ReleaseFlags)
	
	PakReader(const PakReader &) = delete;
	PakReader & operator=(const PakReader &) = delete;
	
	PakReader() : release(0) { }
	~PakReader();
	
	void removeFile(const res::path & file);
	
	/*!
	 * Remove an empty directory.
	 * If the given directory is not empty, no action is taken.
	 * \return true if the directory was removed.
	 */
	bool removeDirectory(const res::path & name);
	
	/*!
	 * Add a file or directory from the filesystem to the virtual resource hierarchy.
	 *
	 * If path refers to a directory, add all files sll folders and files under this
	 * directory will be inserted and their name converted to lowercase.
	 * The mount point name will not be modified (case-sensitive).
	 *
	 * \param path Directory on the filesystem that will be imported in this PakDirectory
	 * \param mount Mount point in this PakDirectory (case-sensitive)
	 * \return false if there were problems (some data may have been read)
	 */
	bool addFiles(const fs::path & path, const res::path & mount = res::path());
	
	bool addArchive(const fs::path & pakfile, const PakFilter * filter = nullptr);
	
	/*!
	 * Add a directory from the filesystem on top of the resources added so far, so that removeLayer()
	 * can take it out again. Repeated calls extend the same layer.
	 * Call removeLayer() before adding anything else at the paths used by the layer.
	 *
	 * \param path Directory on the filesystem
	 * \param mount Name of the top level directory in this PakReader (lowercase)
	 * \return false if path is not a directory
	 */
	bool addLayerFiles(const fs::path & path, const std::string & mount);
	
	/*!
	 * Remove everything added by addLayerFiles() and bring back the files it replaced.
	 * The replaced entries are restored, so no file of the layer may be in use.
	 */
	void removeLayer();
	
	[[nodiscard]] bool hasLayer() const { return !m_layerFiles.empty() || !m_layerDirs.empty(); }
	
	void clear();
	
	[[nodiscard]] std::string read(const res::path & name);
	
	[[nodiscard]] std::unique_ptr<PakFileHandle> open(const res::path & name);
	
	#if ARX_HAVE_3DS
	
	/*!
	 * Read the listed files with as few archive reads as possible, for later read() calls.
	 *
	 * The files are sorted by archive and offset, and runs of them with gaps of at most 64 KiB in between
	 * are read with one read each - at most 2 MiB per read and at most 8 MiB of file contents per call
	 * (the rest of the list is not prefetched). A path listed N times is kept for N read() calls.
	 * Files that do not exist, loose files and files in archives held in memory are skipped, and so are
	 * files that would get a read of their own and are listed once (prefetching them saves nothing).
	 * Whatever an earlier call left unconsumed is dropped first.
	 *
	 * Only for the main thread, like read(): file handles (the audio thread) never use the prefetched data.
	 */
	void prefetch(const std::vector<res::path> & files);
	
	//! Drop prefetched contents that were not consumed.
	void clearPrefetch();
	
	#endif
	
	ReleaseFlags getReleaseType() { return release; }
	
	const util::md5::checksum & getChecksum() { return m_checksum; }
	
private:
	
	util::md5::checksum m_checksum;
	ReleaseFlags release;
	std::vector<std::istream *> paks;
	std::vector<res::path> m_layerFiles; //!< Files added by addLayerFiles(), in the order they were added
	std::vector<res::path> m_layerDirs; //!< Directories that only exist because of the layer, parents first
	
	#if ARX_HAVE_3DS
	std::vector<PakFile *> m_prefetchedFiles; //!< Entries that may hold prefetched contents
	#endif
	
	bool addFiles(PakDirectory * dir, const fs::path & path);
	bool addFile(PakDirectory * dir, fs::path path, std::string name);
	void addLayerDirectory(PakDirectory * parent, const std::string & name, const res::path & dirpath,
	                       const fs::path & path);
	
};

DECLARE_FLAGS_OPERATORS(PakReader::ReleaseFlags)

extern PakReader * g_resources;

#endif // ARX_IO_RESOURCE_PAKREADER_H
