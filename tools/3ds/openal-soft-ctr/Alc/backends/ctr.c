/**
 * OpenAL cross platform audio library
 * Copyright (C) 2010 by Chris Robinson
 * This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Library General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 *  License along with this library; if not, write to the
 *  Free Software Foundation, Inc., 59 Temple Place - Suite 330,
 *  Boston, MA  02111-1307, USA.
 * Or go to http://www.gnu.org/copyleft/lgpl.html
 */

#include "config.h"

#include <3ds.h>
#include <stdlib.h>
#include <string.h>
#include "alMain.h"
#include "alu.h"
#include "AL/al.h"
#include "AL/alc.h"
#include "AL/alext.h"

#define BYTES_PER_SAMPLE	4 /* one stereo PCM16 frame */
#define MAX_WAVEBUFFERS		4

/*
 * Output format defaults. Each one can be changed in alsoft.conf, which openal-soft reads from
 * /etc/openal/alsoft.conf (sdmc:/etc/openal/alsoft.conf on the SD card) or from $ALSOFT_CONF:
 * [general] frequency, period_size, periods and [ctr] mixer-core.
 *
 * 22050 Hz is the rate of nearly all game samples, so most sources are mixed without resampling, and every
 * source costs a third less than at the DSP's own 32728 Hz; the DSP converts the channel to its rate itself.
 * 512 frames are 23 ms of audio per buffer, two buffers are queued (46 ms of latency): the mixer holds the
 * device lock for a whole buffer, so a shorter buffer also shortens the waits of the AL calls.
 */
#define CTR_DEFAULT_RATE	22050
#define CTR_DEFAULT_PERIOD	512
#define CTR_DEFAULT_PERIODS	2
#define CTR_MAX_RATE		48000
#define CTR_MIN_PERIOD		64
#define CTR_MAX_PERIOD		4096

/*
 * The mixer thread runs on core 2 of the New 3DS when the process may use it (exheader kernel flag 0x2000,
 * CanAccessCore2 in the RSF): there it no longer takes CPU time from the game's threads on core 0. If the thread
 * cannot be created there (Old 3DS, no permission), it runs on core 0, the application core, as before.
 */
#define CTR_DEFAULT_CORE	2
#define CTR_APP_CORE		0

/*
 * Mixer thread priority (lower value = higher priority): above the application main thread (0x30), so that on
 * core 0 it is never starved, and below the ndsp service thread (0x18), so DSP frame updates are never delayed.
 */
#define CTR_MIXER_PRIORITY	0x20
/* MixSource alone needs ~16 KiB of stack (STACK_DATA_SIZE) */
#define CTR_MIXER_STACK_SIZE	(64*1024)

typedef struct {
    int killNow; /* set by the stopping thread, read by the mixer thread (maybe on another core): atomics */
    Thread thread;
    int core; /* requested core of the mixer thread */
    int threadCore; /* core the mixer thread is created on */
    ALuint rate;
    ALuint period; /* frames per wave buffer */
    ALuint periods; /* wave buffers */
    ndspWaveBuf waveBuf[MAX_WAVEBUFFERS];
    uint8_t *buffer;
} ctr_data;


static const ALCchar ctrDevice[] = "CTR:DSP";

/* ndsp has a single global callback and we always use channel 0: one device at a time. */
static Handle ctrBufferReady;
static int ctrDeviceOpen;

/*
 * Mixer statistics for alcCtrTakeMixStats, since its previous call. The mixer thread adds, the caller takes them
 * with one exchange each (it may run on another core): a buffer mixed between those exchanges is split across two
 * intervals, which is fine for a diagnostic.
 */
static unsigned int ctrStatMixes;
static unsigned int ctrStatMixUsTotal;
static unsigned int ctrStatMixUsMax;
static unsigned int ctrStatSourcesTotal;
static unsigned int ctrStatSourcesMax;
static unsigned int ctrStatSlotsMax;
static unsigned int ctrStatStarved;
static int ctrStatCore = -1; /* core the mixer thread runs on, -1 while it does not run; set by the thread */
static ALuint ctrStatBufferUs;
static u64 ctrStatSince; /* system tick of the previous alcCtrTakeMixStats call; only touched by its caller */

static unsigned int ctr_ticks_to_us(u64 ticks)
{
    u64 us = ticks * 1000u / (SYSCLOCK_ARM11 / 1000u);
    return (us > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (unsigned int)us;
}

static void ctr_stat_max(unsigned int *stat, unsigned int value)
{
    unsigned int max = __atomic_load_n(stat, __ATOMIC_RELAXED);
    while(value > max && !__atomic_compare_exchange_n(stat, &max, value, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
    {
    }
}

static void ctr_note_mix(unsigned int us, unsigned int sources, unsigned int slots)
{
    __atomic_fetch_add(&ctrStatMixes, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&ctrStatMixUsTotal, us, __ATOMIC_RELAXED);
    ctr_stat_max(&ctrStatMixUsMax, us);
    __atomic_fetch_add(&ctrStatSourcesTotal, sources, __ATOMIC_RELAXED);
    ctr_stat_max(&ctrStatSourcesMax, sources);
    ctr_stat_max(&ctrStatSlotsMax, slots);
}

ALC_API void ALC_APIENTRY alcCtrTakeMixStats(ALCctrMixStats *stats)
{
    u64 now = svcGetSystemTick();

    stats->mixes = __atomic_exchange_n(&ctrStatMixes, 0u, __ATOMIC_RELAXED);
    stats->mixUsTotal = __atomic_exchange_n(&ctrStatMixUsTotal, 0u, __ATOMIC_RELAXED);
    stats->mixUsMax = __atomic_exchange_n(&ctrStatMixUsMax, 0u, __ATOMIC_RELAXED);
    stats->sourcesTotal = __atomic_exchange_n(&ctrStatSourcesTotal, 0u, __ATOMIC_RELAXED);
    stats->sourcesMax = __atomic_exchange_n(&ctrStatSourcesMax, 0u, __ATOMIC_RELAXED);
    stats->slotsMax = __atomic_exchange_n(&ctrStatSlotsMax, 0u, __ATOMIC_RELAXED);
    stats->starved = __atomic_exchange_n(&ctrStatStarved, 0u, __ATOMIC_RELAXED);
    stats->core = __atomic_load_n(&ctrStatCore, __ATOMIC_RELAXED);
    stats->bufferUs = __atomic_load_n(&ctrStatBufferUs, __ATOMIC_RELAXED);
    stats->intervalUs = (ctrStatSince != 0) ? ctr_ticks_to_us(now - ctrStatSince) : 0;
    ctrStatSince = now;
}

static void ctr_frame_callback(void *arg)
{
    (void)arg;
    svcSignalEvent(ctrBufferReady);
}

/* True if no wave buffer is queued or playing: the DSP has run out of audio */
static int ctr_queue_empty(const ctr_data *data)
{
    ALuint i;
    for(i = 0; i < data->periods; i++)
    {
        u8 status = data->waveBuf[i].status;
        if(status == NDSP_WBUF_PLAYING || status == NDSP_WBUF_QUEUED)
            return 0;
    }
    return 1;
}

/* Sources and effect slots the last aluMixData went through (sources that stopped are dropped on the next one) */
static void ctr_count_active(ALCdevice *device, unsigned int *sources, unsigned int *slots)
{
    ALCcontext *ctx;

    *sources = 0;
    *slots = 0;
    LockDevice(device);
    for(ctx = device->ContextList; ctx; ctx = ctx->next)
    {
        *sources += (unsigned int)ctx->ActiveSourceCount;
        *slots += (unsigned int)ctx->ActiveEffectSlotCount;
    }
    if(device->DefaultSlot)
        (*slots)++;
    UnlockDevice(device);
}

static void CtrProc(void *ptr)
{
    ALCdevice *Device = (ALCdevice*)ptr;
    ctr_data *data = (ctr_data*)Device->ExtraData;
    ALuint wbi = 0;
    /* Every buffer has been queued once: from then on an empty queue means the DSP ran dry */
    int primed = 0;

    __atomic_store_n(&ctrStatCore, data->threadCore, __ATOMIC_RELAXED);

    while(!__atomic_load_n(&data->killNow, __ATOMIC_ACQUIRE) && Device->Connected)
    {
        ndspWaveBuf *buf = &data->waveBuf[wbi];
        unsigned int sources, slots, us;
        u64 start;

        if(buf->status == NDSP_WBUF_PLAYING || buf->status == NDSP_WBUF_QUEUED)
        {
            /* Signalled by ndsp once per DSP frame */
            svcWaitSynchronization(ctrBufferReady, U64_MAX);
            continue;
        }

        if(primed && ctr_queue_empty(data))
            __atomic_fetch_add(&ctrStatStarved, 1u, __ATOMIC_RELAXED);

        start = svcGetSystemTick();
        aluMixData(Device, buf->data_pcm16, data->period);
        us = ctr_ticks_to_us(svcGetSystemTick() - start);
        ctr_count_active(Device, &sources, &slots);
        ctr_note_mix(us, sources, slots);

        DSP_FlushDataCache(buf->data_pcm16, data->period * BYTES_PER_SAMPLE);
        ndspChnWaveBufAdd(0, buf);
        wbi = (wbi + 1) % data->periods;
        if(wbi == 0)
            primed = 1;
    }

    __atomic_store_n(&ctrStatCore, -1, __ATOMIC_RELAXED);
}

static void ctr_set_format(ALCdevice *device)
{
    ctr_data *data = (ctr_data*)device->ExtraData;

    device->Frequency   = data->rate;
    device->UpdateSize  = data->period;
    device->NumUpdates  = data->periods;
    device->FmtType     = DevFmtShort;
    device->FmtChans    = DevFmtStereo;
}

/* The format from alsoft.conf, or the defaults above */
static void ctr_read_config(ctr_data *data)
{
    ALuint rate = CTR_DEFAULT_RATE;
    ALuint period = CTR_DEFAULT_PERIOD;
    ALuint periods = CTR_DEFAULT_PERIODS;
    int core = CTR_DEFAULT_CORE;

    ConfigValueUInt(NULL, "frequency", &rate);
    ConfigValueUInt(NULL, "period_size", &period);
    ConfigValueUInt(NULL, "periods", &periods);
    ConfigValueInt("ctr", "mixer-core", &core);

    data->rate = clampu(rate, MIN_OUTPUT_RATE, CTR_MAX_RATE);
    data->period = clampu(period, CTR_MIN_PERIOD, CTR_MAX_PERIOD);
    data->periods = clampu(periods, 2, MAX_WAVEBUFFERS);
    if(core < 0 || core > 3)
    {
        WARN("Invalid mixer-core %d, using %d\n", core, CTR_DEFAULT_CORE);
        core = CTR_DEFAULT_CORE;
    }
    data->core = core;
}

static ALCenum ctr_open_playback(ALCdevice *device, const ALCchar *deviceName)
{
    float mix[12] = {
        1.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f
    };
    ctr_data *data;
    Result rc;
    ALuint i;

    if(!deviceName)
        deviceName = ctrDevice;
    else if(strcmp(deviceName, ctrDevice) != 0)
        return ALC_INVALID_VALUE;

    if(ctrDeviceOpen)
        return ALC_INVALID_VALUE;

    data = (ctr_data*)calloc(1, sizeof(*data));
    if(!data)
        return ALC_OUT_OF_MEMORY;
    ctr_read_config(data);

    /* Fails on hardware without the DSP firmware dump (sdmc:/3ds/dspfirm.cdc) */
    rc = ndspInit();
    if(R_FAILED(rc))
    {
        ERR("ndspInit failed: 0x%08lx\n", (unsigned long)rc);
        free(data);
        return ALC_INVALID_DEVICE;
    }

    rc = svcCreateEvent(&ctrBufferReady, RESET_ONESHOT);
    if(R_FAILED(rc))
    {
        ERR("svcCreateEvent failed: 0x%08lx\n", (unsigned long)rc);
        ndspExit();
        free(data);
        return ALC_INVALID_DEVICE;
    }

    data->buffer = linearAlloc(data->periods * data->period * BYTES_PER_SAMPLE);
    if(!data->buffer)
    {
        svcCloseHandle(ctrBufferReady);
        ctrBufferReady = 0;
        ndspExit();
        free(data);
        return ALC_OUT_OF_MEMORY;
    }
    for(i = 0; i < data->periods; i++)
    {
        data->waveBuf[i].data_pcm16 = (s16*)&data->buffer[data->period * BYTES_PER_SAMPLE * i];
        data->waveBuf[i].nsamples = data->period;
    }

    /* Output mode (mono/stereo/surround) stays as ndspInit read it from the system settings. The DSP converts the
     * channel's rate to its own with its polyphase filter, at no cost to the CPU. */
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(0, (float)data->rate);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    ndspChnSetMix(0, mix);

    device->szDeviceName = strdup(deviceName);
    device->ExtraData = data;
    ctr_set_format(device);
    SetDefaultChannelOrder(device);

    __atomic_store_n(&ctrStatBufferUs, (ALuint)((u64)data->period * 1000000u / data->rate), __ATOMIC_RELAXED);
    ndspSetCallback(ctr_frame_callback, NULL);
    ctrDeviceOpen = 1;

    TRACE("CTR:DSP %u Hz, %u x %u frames, mixer on core %d requested\n", data->rate, data->periods, data->period,
          data->core);

    return ALC_NO_ERROR;
}

static void ctr_close_playback(ALCdevice *device)
{
    ctr_data *data = (ctr_data*)device->ExtraData;

    ndspSetCallback(NULL, NULL);
    ndspChnWaveBufClear(0);
    ndspExit();
    svcCloseHandle(ctrBufferReady);
    ctrBufferReady = 0;
    linearFree(data->buffer);
    free(data);
    device->ExtraData = NULL;
    ctrDeviceOpen = 0;
}

static ALCboolean ctr_reset_playback(ALCdevice *device)
{
    /* The DSP channel is set up at open: ignore requested rate/format and mix in ours */
    ctr_set_format(device);
    SetDefaultWFXChannelOrder(device);
    return ALC_TRUE;
}

static ALCboolean ctr_start_playback(ALCdevice *device)
{
    ctr_data *data = (ctr_data*)device->ExtraData;
    data->threadCore = data->core;
    data->thread = threadCreate(CtrProc, device, CTR_MIXER_STACK_SIZE, CTR_MIXER_PRIORITY, data->threadCore, false);
    if(!data->thread && data->threadCore != CTR_APP_CORE)
    {
        WARN("Mixer thread not created on core %d, using core %d\n", data->threadCore, CTR_APP_CORE);
        data->threadCore = CTR_APP_CORE;
        data->thread = threadCreate(CtrProc, device, CTR_MIXER_STACK_SIZE, CTR_MIXER_PRIORITY, data->threadCore, false);
    }
    if(!data->thread)
    {
        ERR("Mixer thread not created\n");
        return ALC_FALSE;
    }

    return ALC_TRUE;
}

static void ctr_stop_playback(ALCdevice *device)
{
    ctr_data *data = (ctr_data*)device->ExtraData;

    if(!data->thread)
        return;

    __atomic_store_n(&data->killNow, 1, __ATOMIC_RELEASE);
    svcSignalEvent(ctrBufferReady);
    threadJoin(data->thread, U64_MAX);
    threadFree(data->thread);
    data->thread = NULL;

    __atomic_store_n(&data->killNow, 0, __ATOMIC_RELAXED);
}

static const BackendFuncs ctr_funcs = {
    ctr_open_playback,
    ctr_close_playback,
    ctr_reset_playback,
    ctr_start_playback,
    ctr_stop_playback,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL
};

ALCboolean alc_ctr_init(BackendFuncs *func_list)
{
    *func_list = ctr_funcs;
    return ALC_TRUE;
}

void alc_ctr_deinit(void)
{
}

void alc_ctr_probe(enum DevProbe type)
{
    switch(type)
    {
        case ALL_DEVICE_PROBE:
            AppendAllDeviceList(ctrDevice);
            break;
        case CAPTURE_DEVICE_PROBE:
            break;
    }
}
