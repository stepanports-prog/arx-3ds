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

#ifndef ARX_IO_RESOURCE_SPANPREFETCH_H
#define ARX_IO_RESOURCE_SPANPREFETCH_H

#include <stddef.h>

/*!
 * \file
 * Limits of the read-ahead of PakReader::prefetch() and SaveBlock::prefetch(): the files to prefetch are
 * sorted by offset and runs of them are read with one read each (a span), because on the 3DS every read
 * from the SD card costs milliseconds regardless of its size.
 */

//! Gaps of up to this size between prefetched files are read along instead of starting another read
inline constexpr size_t PREFETCH_MAX_GAP = 64 * 1024;

//! Largest single read of a prefetch, which bounds the temporary buffer
inline constexpr size_t PREFETCH_MAX_SPAN = 2 * 1024 * 1024;

//! Largest total of stored file contents kept by one prefetch call
inline constexpr size_t PREFETCH_MAX_TOTAL = 8 * 1024 * 1024;

#endif // ARX_IO_RESOURCE_SPANPREFETCH_H
