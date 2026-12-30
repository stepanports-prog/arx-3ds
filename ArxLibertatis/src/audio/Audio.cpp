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

#include "audio/Audio.h"

#include <new>
#include <algorithm>
#include <atomic>
#include <limits>
#include <mutex>

#include "Configure.h"

#include "audio/AudioResource.h"
#include "audio/Mixer.h"
#include "audio/Sample.h"
#include "audio/Ambiance.h"
#include "audio/AudioGlobal.h"
#include "audio/AudioBackend.h"
#include "audio/AudioSource.h"
#include "audio/AudioEnvironment.h"
#if ARX_HAVE_OPENAL
	#include "audio/openal/OpenALBackend.h"
#endif

#include "io/log/Logger.h"
#if ARX_HAVE_3DS
#include "io/resource/PakReader.h"
#endif

#include "platform/Thread.h"
#include "platform/Time.h"
#include "platform/profiler/Profiler.h"
#if ARX_HAVE_3DS
#include "platform/ctr/CtrSystem.h"
#endif

#include "util/Range.h"


namespace audio {

static std::mutex g_mutex;

#if ARX_HAVE_3DS

// The sound update thread did not stop in time (threadStop): it may still be inside an update, so the backend
// and the resources are never released or replaced again, the process exit reclaims them
static bool g_abandoned = false;

/*
 * On the console a sound update pass held g_mutex for up to seconds with many sources (decisions/0007), and the
 * main thread waited for it in its per-frame listener update. That update now leaves its values here when the lock
 * is taken; the sound update pass applies them before it releases the lock (SoundUpdateThread::update), or the next
 * listener update that gets the lock does. Only the latest values are kept.
 */
struct PendingListener {
	Vec3f position;
	Vec3f front;
	Vec3f up;
	bool valid = false;
};
static std::mutex g_pendingListenerMutex; // taken alone or inside g_mutex, never the other way round
static PendingListener g_pendingListener;

// Called with g_mutex held
static void applyPendingListener() {
	
	PendingListener listener;
	{
		std::scoped_lock lock(g_pendingListenerMutex);
		listener = g_pendingListener;
		g_pendingListener.valid = false;
	}
	
	if(listener.valid) {
		backend->setListenerPosition(listener.position);
		backend->setListenerOrientation(listener.front, listener.up);
	}
}

static unsigned int toTraceUs(PlatformDuration duration) {
	// A steady clock, never negative; over 71 minutes would not fit
	return unsigned(std::min<s64>(toUs(duration), std::numeric_limits<unsigned>::max()));
}

#endif

aalError init(std::string_view backendName, std::string_view deviceName, HRTFAttribute hrtf) {
	
	#if ARX_HAVE_3DS
	if(g_abandoned) {
		LogError << "Audio was left open by a stuck sound update thread, not initializing it again";
		return AAL_ERROR_INIT;
	}
	#endif
	
	// Clean any initialized data
	clean();
	
	LogDebug("Init");
	
	if(backendName == "none") {
		// No backend at all: the engine runs without sound, as when no device can be opened
		LogInfo << "Audio disabled by config";
		return AAL_ERROR_INIT;
	}
	
	#if ARX_HAVE_3DS
	if(!ctrEnsureDspFirmware()) {
		LogWarning << "Automatic DSP setup failed; if sound is unavailable, use Rosalina > Miscellaneous options > Dump DSP firmware";
	}
	#endif
	
	bool autoBackend = (backendName == "auto");
	aalError error = AAL_ERROR_INIT;
	
	for(int i = 0; i < 2 && !backend; i++) {
		bool first = (i == 0);
		
		bool matched = false;
		
		#if ARX_HAVE_OPENAL
		if(!backend && first == (autoBackend || backendName == "OpenAL")) {
			matched = true;
			LogDebug("initializing OpenAL backend");
			OpenALBackend * _backend = new OpenALBackend();
			if(!deviceName.empty() && deviceName != "auto") {
				error = _backend->init(deviceName, hrtf);
				if(error) {
					LogWarning << "Could not open device \"" << deviceName
					           << "\", retrying with default device";
				}
			}
			if(error) {
				error = _backend->init(std::string_view(), hrtf);
			}
			if(!error) {
				backend = _backend;
			} else {
				delete _backend;
			}
		}
		#endif
		
		if(first && !matched) {
			LogError << "Unknown backend: " << backendName;
		}
	}
	
	#if !ARX_HAVE_OPENAL
	ARX_UNUSED(autoBackend);
	#endif
	
	if(!backend) {
		LogError << "No working backend available";
		return error;
	}
	
	session_time = platform::getTime();
	
	return AAL_OK;
}

void clean() {
	
	if(!backend) {
		return;
	}
	
	#if ARX_HAVE_3DS
	if(g_abandoned) {
		return;
	}
	#endif
	
	LogDebug("Clean");
	
	#if ARX_HAVE_3DS
	{
		std::scoped_lock lock(g_pendingListenerMutex);
		g_pendingListener.valid = false;
	}
	#endif
	
	g_ambiances.clear();
	g_samples.clear();
	g_mixers.clear();
	g_environments.clear();
	
	delete backend, backend = nullptr;
	
	ambiance_path.clear();
	environment_path.clear();
	
}

#define AAL_ENTRY \
	if(!backend) { \
		return AAL_ERROR_INIT; \
	}

#define AAL_ENTRY_V(value) \
	if(!backend) { \
		return (value); \
	}

#define AAL_ENTRY_VOID \
	if(!backend) { \
		return; \
	}

std::vector<std::string> getDevices() {
	
	AAL_ENTRY_V(std::vector<std::string>())
	
	std::scoped_lock lock(g_mutex);
	
	return backend->getDevices();
}

void setAmbiancePath(const res::path & path) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	ambiance_path = path;
}

void setEnvironmentPath(const res::path & path) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	environment_path = path;
}

void setReverbEnabled(bool enable) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	backend->setReverbEnabled(enable);
}

bool isReverbSupported() {
	
	AAL_ENTRY_V(false)
	
	std::scoped_lock lock(g_mutex);
	
	return backend->isReverbSupported();
}

void setHRTFEnabled(HRTFAttribute enable) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	backend->setHRTFEnabled(enable);
}

HRTFStatus getHRTFStatus() {
	
	AAL_ENTRY_V(HRTFUnavailable)
	
	std::scoped_lock lock(g_mutex);
	
	return backend->getHRTFStatus();
}

// Resource creation

MixerId createMixer() {
	
	AAL_ENTRY_V(MixerId())
	
	std::scoped_lock lock(g_mutex);
	
	Mixer * mixer = new Mixer(nullptr);
	MixerId mixerHandle = g_mixers.add(mixer);
	
	arx_assert(mixerHandle != MixerId());
	LogDebug("createMixer " << mixerHandle << " root");
	
	return mixerHandle;
}

MixerId createMixer(MixerId parent) {
	
	AAL_ENTRY_V(MixerId())
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_mixers.isValid(parent)) {
		return { };
	}
	
	Mixer * parentMixer = g_mixers[parent];
	Mixer * mixer = new Mixer(parentMixer);
	MixerId mixerHandle = g_mixers.add(mixer);
	
	arx_assert(mixerHandle != MixerId());
	LogDebug("createMixer " << mixerHandle << " parent=" << parent);
	
	return mixerHandle;
}


SampleHandle createSample(const res::path & name) {
	
	AAL_ENTRY_V(SampleHandle())
	
	std::scoped_lock lock(g_mutex);
	
	Sample * sample = new Sample(name);
	
	#if ARX_HAVE_3DS
	// Reading the header costs one SD card read per sample (hundreds at startup, seconds on the console) and nothing
	// needs it before the sample plays: only look the file up here (no I/O), the header is read on first use
	// (Sample::ensureLoaded, OpenALSource::init). Callers use the result to probe for files, which this keeps.
	const aalError error = g_resources->getFile(name) ? AAL_OK : AAL_ERROR_FILEIO;
	#else
	const aalError error = sample->load();
	#endif
	
	if(error) {
		delete sample;
		LogDebug("createSample " << name << " failed !");
		return { };
	} else {
		SampleHandle sampleHandle = g_samples.add(sample);
		arx_assert(sampleHandle != SampleHandle());
		sample->reference();
		#if ARX_HAVE_3DS
		LogDebug("createSample " << name << " -> " << sampleHandle); // The length is not known yet
		#else
		LogDebug("createSample " << name << " -> " << sampleHandle << " len " << sample->getLength());
		#endif
		return sampleHandle;
	}
	
}

AmbianceId createAmbiance(const res::path & name, PlayingAmbianceType type) {
	
	AAL_ENTRY_V(AmbianceId())
	
	std::scoped_lock lock(g_mutex);
	
	Ambiance * ambiance = new Ambiance(name);
	if(ambiance->load()) {
		delete ambiance;
		LogError << "Ambiance " << name << " not found";
		return { };
	}
	
	AmbianceId ambianceId = g_ambiances.add(ambiance);
	arx_assert(ambianceId != AmbianceId());
	
	LogDebug("createAmbiance " << ambiance->getName() << " " << int(type));
	ambiance->setType(type);
	
	return ambianceId;
}

EnvId createEnvironment(const res::path & name) {
	
	AAL_ENTRY_V(EnvId())
	
	std::scoped_lock lock(g_mutex);
	
	Environment * env = new Environment(name);
	if(env->load()) {
		delete env;
		LogError << "Environment " << name << " not found";
		return { };
	}
	
	EnvId environmentId = g_environments.add(env);
	arx_assert(environmentId != EnvId());
	
	return environmentId;
}

// Resource destruction

void deleteSample(SampleHandle sampleHandle) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_samples.isValid(sampleHandle)) {
		return;
	}
	
	g_samples.remove(sampleHandle);
}

void deleteAmbiance(AmbianceId ambianceId) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_ambiances.isValid(ambianceId)) {
		return;
	}
	
	g_ambiances.remove(ambianceId);
}

void deleteAmbianceAll() {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	g_ambiances.clear();
}


AmbianceId getAmbiance(const res::path & name) {
	
	AAL_ENTRY_V(AmbianceId())
	
	std::scoped_lock lock(g_mutex);
	
	for(size_t i = 0; i < g_ambiances.size(); i++) {
		Ambiance * ambiance = g_ambiances[AmbianceId(i)];
		if(ambiance && ambiance->getName() == name) {
			return AmbianceId(i);
		}
	}
	
	return { };
}

EnvId getEnvironment(const res::path & name) {
	
	AAL_ENTRY_V(EnvId())
	
	std::scoped_lock lock(g_mutex);
	
	for(size_t i = 0; i < g_environments.size(); i++) {
		Environment * environment = g_environments[EnvId(i)];
		if(environment && environment->name == name) {
			return EnvId(i);
		}
	}
	
	return { };
}

// Listener settings

void setUnitFactor(float factor) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	LogDebug("SetUnitFactor " << factor);
	
	backend->setUnitFactor(factor);
}

void setRolloffFactor(float factor) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	LogDebug("SetRolloffFactor " << factor);
	
	backend->setRolloffFactor(factor);
}

void setListenerPosition(const Vec3f & position, const Vec3f & front, const Vec3f & up) {
	
	AAL_ENTRY_VOID
	
	#if ARX_HAVE_3DS
	// Called by the main thread every frame: it does not wait for a sound update pass (see PendingListener)
	{
		std::scoped_lock pending(g_pendingListenerMutex);
		g_pendingListener = { position, front, up, true };
	}
	std::unique_lock lock(g_mutex, std::try_to_lock);
	if(!lock.owns_lock()) {
		ctrNoteSoundLockBusy();
		return;
	}
	applyPendingListener();
	#else
	std::scoped_lock lock(g_mutex);
	
	backend->setListenerPosition(position);
	backend->setListenerOrientation(front, up);
	#endif
}

void setListenerEnvironment(EnvId environmentId) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_environments.isValid(environmentId)) {
		return;
	}
	
	LogDebug("SetListenerEnvironment " << g_environments[environmentId]->name);
	
	backend->setListenerEnvironment(*g_environments[environmentId]);
}

// Mixer setup

void setMixerVolume(MixerId mixerId, float volume) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_mixers.isValid(mixerId)) {
		return;
	}
	
	LogDebug("SetMixerVolume " << mixerId.handleData() << " volume=" << volume);
	
	g_mixers[mixerId]->setVolume(volume);
}

// Mixer control

void mixerStop(MixerId mixerId) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_mixers.isValid(mixerId)) {
		return;
	}
	
	LogDebug("MixerStop " << mixerId.handleData());
	
	g_mixers[mixerId]->stop();
}

void mixerPause(MixerId mixerId) {
	
	AAL_ENTRY_VOID;
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_mixers.isValid(mixerId)) {
		return;
	}
	
	LogDebug("MixerPause " << mixerId.handleData());
	
	g_mixers[mixerId]->pause();
}

void mixerResume(MixerId mixerId) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_mixers.isValid(mixerId)) {
		return;
	}
	
	LogDebug("MixerResume " << mixerId.handleData());
	
	g_mixers[mixerId]->resume();
}

// Sample setup

void setSampleVolume(SourcedSample sourceId, float volume) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	Source * source = backend->getSource(sourceId);
	if(!source) {
		return;
	}
	
	source->setVolume(volume);
}

void setSamplePitch(SourcedSample sourceId, float pitch) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	Source * source = backend->getSource(sourceId);
	if(!source) {
		return;
	}
	
	source->setPitch(pitch);
}

void setSamplePosition(SourcedSample sourceId, const Vec3f & position) {
	
	AAL_ENTRY_VOID
	
	#if ARX_HAVE_3DS
	// Every caller sends the position again each frame (lights and burning entities, spells, speech), so while a sound
	// update pass holds the lock this frame's position is dropped instead of waited for (see PendingListener)
	std::unique_lock lock(g_mutex, std::try_to_lock);
	if(!lock.owns_lock()) {
		ctrNoteSoundLockBusy();
		return;
	}
	#else
	std::scoped_lock lock(g_mutex);
	#endif
	
	Source * source = backend->getSource(sourceId);
	if(!source) {
		return;
	}
	
	source->setPosition(position);
}

// Sample status

aalError getSampleName(SampleHandle sampleHandle, res::path & name) {
	
	name.clear();
	
	AAL_ENTRY
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_samples.isValid(sampleHandle)) {
		return AAL_ERROR_HANDLE;
	}
	
	name = g_samples[sampleHandle]->getName();
	
	return AAL_OK;
}

aalError getSampleLength(SampleHandle sampleHandle, size_t & length) {
	
	length = 0;
	
	AAL_ENTRY
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_samples.isValid(sampleHandle)) {
		return AAL_ERROR_HANDLE;
	}
	
	Sample * sample = g_samples[sampleHandle];
	#if ARX_HAVE_3DS
	// The header may not have been read yet (createSample), without it the format below is empty
	if(aalError error = sample->ensureLoaded()) {
		return error;
	}
	#endif
	const PCMFormat & format = sample->getFormat();
	
	length = size_t(u64(sample->getLength()) * 1000 / (format.frequency * format.channels * (format.quality >> 3)));
	
	return AAL_OK;
}

bool isSamplePlaying(SourcedSample sourceId) {
	
	AAL_ENTRY_V(false)
	
	std::scoped_lock lock(g_mutex);
	
	Source * source = backend->getSource(sourceId);
	if(!source) {
		return false;
	}
	
	return source->isPlaying();
}

// Sample control

SourcedSample samplePlay(SampleHandle sampleHandle, const Channel & channel, unsigned playCount) {
	
	AAL_ENTRY_V(SourcedSample())
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_samples.isValid(sampleHandle) || !g_mixers.isValid(channel.mixer)) {
		return SourcedSample(SourceHandle(), sampleHandle);
	}
	
	LogDebug("SamplePlay " << g_samples[sampleHandle]->getName() << " play_count=" << playCount);
	
	Source * source = backend->createSource(sampleHandle, channel);
	if(!source) {
		return SourcedSample(SourceHandle(), sampleHandle);
	}
	
	if(source->play(playCount)) {
		return SourcedSample(SourceHandle(), sampleHandle);
	}
	
	if(channel.flags & FLAG_AUTOFREE) {
		g_samples[sampleHandle]->dereference();
	}
	
	return source->getId();
}

void sampleStop(SourcedSample sourceId) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	Source * source = backend->getSource(sourceId);
	if(!source) {
		return;
	}
	
	LogDebug("SampleStop " << source->getSample()->getName());
	
	source->stop();
}

void getSourceInfos(std::vector<SourceInfo> & infos) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	for(audio::Backend::source_iterator p = audio::backend->sourcesBegin(); p != audio::backend->sourcesEnd(); ++p) {
		if(*p) {
			audio::Source * s = *p;
			SourceInfo si;
			si.source = s->getId().source();
			si.status = s->getStatus();
			si.sample = s->getId().getSampleId();
			si.sampleName = s->getSample()->getName().string();
			infos.push_back(si);
		}
	}
	
}


// Ambiance setup

void setAmbianceVolume(AmbianceId ambianceId, float volume) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_ambiances.isValid(ambianceId)) {
		return;
	}
	
	LogDebug("SetAmbianceVolume " << g_ambiances[ambianceId]->getName() << " " << volume);
	
	g_ambiances[ambianceId]->setVolume(volume);
}

// Ambiance status

void getAmbianceInfos(std::vector<AmbianceInfo> & infos) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	for(const Ambiance & ambiance : util::nonnull(g_ambiances)) {
		AmbianceInfo info;
		info.name = ambiance.getName();
		info.type = ambiance.getType();
		if(ambiance.getChannel().flags & FLAG_VOLUME) {
			info.volume = ambiance.getChannel().volume;
		} else {
			info.volume = DEFAULT_VOLUME;
		}
		info.isLooped = ambiance.isLooped();
		infos.push_back(info);
	}
	
}


// Ambiance control

void ambiancePlay(AmbianceId ambianceId, const Channel & channel, bool loop, PlatformDuration fadeInterval) {
	
	arx_assert(channel.flags & FLAG_VOLUME);
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_ambiances.isValid(ambianceId) || !g_mixers.isValid(channel.mixer)) {
		return;
	}
	
	LogDebug("AmbiancePlay " << g_ambiances[ambianceId]->getName() << " loop=" << loop
	         << " fade=" << toMsf(fadeInterval));
	
	g_ambiances[ambianceId]->play(channel, loop, fadeInterval);
}

void ambianceStop(AmbianceId ambianceId, PlatformDuration fadeInterval) {
	
	AAL_ENTRY_VOID
	
	std::scoped_lock lock(g_mutex);
	
	if(!g_ambiances.isValid(ambianceId)) {
		return;
	}
	
	LogDebug("AmbianceStop " << g_ambiances[ambianceId]->getName() << " " << toMsf(fadeInterval));
	
	g_ambiances[ambianceId]->stop(fadeInterval);
}

class SoundUpdateThread final : public StoppableThread {
	
	#if ARX_HAVE_3DS
	// Bounded stop (stopWithin): the HOME menu's "close" waits for the process to end, a hung join would keep it
	std::atomic<bool> m_quit = false;
	std::atomic<bool> m_finished = false;
	#endif
	
	void update();
	
	void run() override {
		
		while(!isStopRequested()) {
			
			ARX_PROFILE("SoundUpdate");
			
			sleep(100ms);
			
			#if ARX_HAVE_3DS
			if(m_quit) {
				break;
			}
			#endif
			
			#if ARX_HAVE_3DS
			try {
				update();
			} catch(const std::bad_alloc &) {
				// A failed stream/header allocation must not terminate the audio thread and the whole game.
				// The mutex in update() has unwound; later passes can recover as sources finish.
				LogWarning << "Audio update skipped: out of memory";
			}
			#else
			update();
			#endif
		}
		
		#if ARX_HAVE_3DS
		m_finished = true;
		#endif
	}
	
public:
	
	#if ARX_HAVE_3DS
	//! Ask the thread to stop and wait at most `timeout` for it to leave run(). False if it is still running.
	bool stopWithin(PlatformDuration timeout);
	#endif
	
};

#if ARX_HAVE_3DS
bool SoundUpdateThread::stopWithin(PlatformDuration timeout) {
	
	m_quit = true;
	
	const PlatformInstant deadline = platform::getTime() + timeout;
	while(!m_finished) {
		if(platform::getTime() >= deadline) {
			return false;
		}
		sleep(5ms);
	}
	
	// run() has returned, only the thread's epilogue is left
	waitForCompletion();
	return true;
}
#endif

void SoundUpdateThread::update() {
	
	ARX_PROFILE_FUNC();
	
	AAL_ENTRY_VOID
	
	#if ARX_HAVE_3DS
	// Frame summary line on the 3DS (decisions/0005-bringup-bugs.md): wall times of the pass, of the wait for the
	// lock and of reading and decoding sample data (g_streamTime); the rest is AL calls and bookkeeping. All of them
	// include the time threads of higher priority on the same core take in between.
	const PlatformInstant start = platform::getTime();
	#endif
	
	std::scoped_lock lock(g_mutex);
	
	#if ARX_HAVE_3DS
	const PlatformInstant locked = platform::getTime();
	g_streamTime = 0;
	#endif
	
	session_time = platform::getTime();
	
	// Update sources
	for(Backend::source_iterator p = backend->sourcesBegin(); p != backend->sourcesEnd();) {
		Source * source = *p;
		if(source && (source->update(), source->isIdle())) {
			p = backend->deleteSource(p);
		} else {
			++p;
		}
	}
	
	// Update ambiances
	for(AmbianceList::iterator i = g_ambiances.begin(); i != g_ambiances.end();) {
		Ambiance * ambiance = *i;
		if(ambiance) {
			ambiance->update();
			if(ambiance->getChannel().flags & FLAG_AUTOFREE && ambiance->isIdle()) {
				i = g_ambiances.remove(i);
			} else {
				++i;
			}
		} else {
			++i;
		}
	}
	
	// Update samples
	for(SampleList::iterator i = g_samples.begin(); i != g_samples.end();) {
		Sample * sample = *i;
		if(sample && sample->isReferenced() < 1) {
			i = g_samples.remove(i);
		} else {
			++i;
		}
	}
	
	#if ARX_HAVE_3DS
	// A listener update of the main thread that came during this pass
	applyPendingListener();
	
	unsigned int sources = 0;
	for(Backend::source_iterator p = backend->sourcesBegin(); p != backend->sourcesEnd(); ++p) {
		if(*p) {
			sources++;
		}
	}
	ctrNoteSoundUpdate(toTraceUs(platform::getTime() - start), toTraceUs(locked - start), toTraceUs(g_streamTime),
	                   sources);
	#endif
	
}

static SoundUpdateThread * updateThread = nullptr;

void threadStart() {
	
	arx_assert(!updateThread);
	
	updateThread = new SoundUpdateThread();
	updateThread->setThreadName("Sound Update");
	updateThread->start();
}

bool threadStop() {
	
	if(!updateThread) {
		return true;
	}
	
	#if ARX_HAVE_3DS
	// The thread sleeps 100 ms between updates, so it normally leaves within that
	if(!updateThread->stopWithin(500ms)) {
		// Probably blocked inside update(): deleting it or the backend under it would crash, so both are leaked
		// and the process exit reclaims them
		LogError << "Sound update thread did not stop within 500 ms";
		ctrTraceEvent("shutdown: sound update thread still running after 500 ms, audio left open");
		g_abandoned = true;
		updateThread = nullptr;
		return false;
	}
	ctrTraceEvent("shutdown: sound update thread stopped");
	#else
	updateThread->stop();
	#endif
	
	delete updateThread, updateThread = nullptr;
	return true;
}

} // namespace audio
