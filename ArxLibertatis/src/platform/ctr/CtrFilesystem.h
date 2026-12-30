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

#ifndef ARX_PLATFORM_CTR_CTRFILESYSTEM_H
#define ARX_PLATFORM_CTR_CTRFILESYSTEM_H

/*
 * What the newlib file functions of libctru leave out, for io/fs/FilesystemPOSIX.cpp.
 * The libctru headers stay in the C file, see CtrSystem.h.
 */

#ifdef __cplusplus
extern "C" {
#endif

/*!
 * Modification time of a file as a Unix timestamp (the 3DS clock is local time), or 0 if it cannot be read.
 *
 * libctru's stat() only fills in the type and size: st_mtime is always 0. The time has to be asked from the
 * FS archive (archive_getmtime). Paths without a device prefix are on the SD card.
 */
long long ctrFileWriteTime(const char * path);

#ifdef __cplusplus
}
#endif

#endif // ARX_PLATFORM_CTR_CTRFILESYSTEM_H
