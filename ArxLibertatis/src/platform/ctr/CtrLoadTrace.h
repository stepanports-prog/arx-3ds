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

#ifndef ARX_PLATFORM_CTR_CTRLOADTRACE_H
#define ARX_PLATFORM_CTR_CTRLOADTRACE_H

/*
 * Timing of the game start and of level loads on the 3DS, as "load:" lines in sdmc:/arx-debug.txt.
 * The C++ code uses it through platform/LoadTrace.h, which compiles to nothing on other platforms.
 *
 * Leaf operations (pak reads, image decoding, texture uploads...) are timed in scopes that nest like a
 * profiler's: while an inner scope is open, the outer one's time stands still, so every counter holds the
 * self time of its operation. Each stage line prints the counters gathered since the previous line and
 * clears them. Main thread only: calls from any other thread (the sound update thread also reads the paks)
 * return at once.
 */

#ifdef __cplusplus
extern "C" {
#endif

//! Counters of the stage lines and their units
enum CtrLoadCounter {
	CTR_LOAD_PAK_READ,     //!< seek and read in a .pak file (bytes)
	CTR_LOAD_PAK_INFLATE,  //!< blast() decompression of a .pak entry (bytes out)
	CTR_LOAD_FILE_READ,    //!< loose files outside the .pak files and save block chunks (bytes)
	CTR_LOAD_IMAGE_DECODE, //!< image decoding, colour key and grayscale conversion (texels)
	CTR_LOAD_TEX_PAD,      //!< texture upload: padding to a power of two and expanding to RGBA8 (texels)
	CTR_LOAD_TEX_TILE,     //!< texture upload: creating the GPU texture, tiling into it, cache flush (texels)
	CTR_LOAD_TEX_FIND,     //!< TextureContainer::Find, a walk over the list of all textures (calls)
	CTR_LOAD_FONT_GLYPHS,  //!< FreeType glyph rendering into the font atlas (glyphs)
	CTR_LOAD_SCRIPT,       //!< loading an entity script, without the nested read (bytes of script text)
	CTR_LOAD_FTL,          //!< ARX_FTL_Load without the nested reads and textures (calls)
	CTR_LOAD_COUNTERS
};

//! Open a scope of the given counter; it nests in the scope opened last.
void ctrLoadScopeBegin(enum CtrLoadCounter counter);
//! Close the scope opened last: add its self time and the given units to its counter.
void ctrLoadScopeEnd(unsigned int units);
//! One stage line with the counters since the previous one (sdmc:/arx-debug.txt), then clear them.
void ctrLoadStage(const char * name);
//! For the crash report: the last stage line, how long ago it was written and the scopes still open, innermost last.
void ctrLoadDescribe(char * buffer, unsigned int size);
/*!
 * Largest block malloc() can return right now, rounded down to 64 KiB, found with trial allocations
 * (as "largest free" in the stage lines of a few stages: a probe briefly holds nearly all of that block).
 * Main thread only: 0 on other threads.
 * Safe after std::bad_alloc; do not call if the heap may be corrupted.
 */
unsigned int ctrLargestFreeKiB(void);
/*!
 * Room the heap still has to grow (newlib's sbrk up to libctru's fake_heap_end), in KiB: a malloc() larger than
 * the largest free block can only be served from there. No allocation, any thread.
 */
unsigned int ctrHeapRoomKiB(void);

#ifdef __cplusplus
}
#endif

#endif // ARX_PLATFORM_CTR_CTRLOADTRACE_H
