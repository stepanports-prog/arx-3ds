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

#ifndef ARX_AUDIO_SAMPLE_H
#define ARX_AUDIO_SAMPLE_H

#include <stddef.h>
#include <memory>

#include "Configure.h"

#include "audio/AudioTypes.h"
#include "audio/AudioResource.h"
#include "io/resource/ResourcePath.h"

namespace audio {

class Stream;

class Sample final : public ResourceHandle {
	
public:
	
	explicit Sample(res::path name);
	~Sample() override;
	
	/*!
	 * Reads the header.
	 * \param dataStream if not null, receives the stream that read the header, positioned at the start of the
	 *                   sample data, so that whoever plays the sample does not open the file again
	 */
	aalError load(std::unique_ptr<Stream> * dataStream = nullptr);
	
	#if ARX_HAVE_3DS
	/*!
	 * Reads the header if that has not been done yet: on the 3DS createSample() only checks that the file exists,
	 * as reading the headers of all samples at startup costs one SD card read each (seconds in all).
	 * The header is read at most once: after a failure the same error is returned without reading again.
	 * \param dataStream as for load(): receives the stream if the header is read now, is left empty otherwise
	 * Called with the audio lock held, like everything that uses samples.
	 */
	aalError ensureLoaded(std::unique_ptr<Stream> * dataStream = nullptr);
	//! The header could not be read: ensureLoaded() fails again without reading, the sample can never play
	bool isUnplayable() const { return m_loaded && m_loadError != AAL_OK; }
	#endif
	
	const res::path & getName() const { return m_name; }
	#if ARX_HAVE_3DS
	// Read the header on first use; a sample whose header cannot be read has a length of 0 and an empty format
	size_t getLength() {
		ensureLoaded();
		return m_length;
	}
	const PCMFormat & getFormat() {
		ensureLoaded();
		return m_format;
	}
	#else
	size_t getLength() const { return m_length; }
	const PCMFormat & getFormat() const { return m_format; }
	#endif
	
private:
	
	res::path m_name;
	size_t m_length;
	PCMFormat m_format;
	#if ARX_HAVE_3DS
	bool m_loaded = false; // The header has been read (m_length may be 0 for an empty sample) or reading it failed
	aalError m_loadError = AAL_OK; // Result of reading the header once m_loaded is set
	#endif
	
};

} // namespace audio

#endif // ARX_AUDIO_SAMPLE_H
