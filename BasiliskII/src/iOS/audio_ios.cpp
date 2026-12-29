/*
 *  audio_ios.cpp - Sound output for iPadOS, with an audio queue
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include "sysdeps.h"

#define noErr native_noErr		// The old Mac has its own (see macos_util.h)
#define Point native_Point
#define Rect native_Rect
#define ProcPtr native_ProcPtr
#include <AudioToolbox/AudioToolbox.h>
#undef noErr
#undef Point
#undef Rect
#undef ProcPtr
#include <dispatch/dispatch.h>
#include <algorithm>

#include "ios_core.h"
#include "cpu_emulation.h"
#include "main.h"
#include "prefs.h"
#include "user_strings.h"
#include "audio.h"
#include "audio_defs.h"
#include "saved_state.h"

#define DEBUG 0
#include "debug.h"

static const int MAX_VOLUME = 0x0100;
static const int BUFFERS = 3;

static int sample_rate_index = 0, sample_size_index = 0, channel_count_index = 0;
static int main_volume = MAX_VOLUME, speaker_volume = MAX_VOLUME;
static bool main_mute = false, speaker_mute = false;

static AudioQueueRef queue = NULL;
static volatile bool closing = false;
static dispatch_semaphore_t irq_done = NULL;	// The old Mac has the next block ready


/*
 *  The queue wants more sound (on its own thread). It gets 16 bits and two channels,
 *  whatever the old Mac makes.
 */

static void fill(int16 *out, int frames)
{
	memset(out, 0, frames * 4);
	if (AudioStatus.num_sources == 0 || closing)
		return;

	// Ask for a block. The old Mac may have stopped: go on without it then
	while (dispatch_semaphore_wait(irq_done, DISPATCH_TIME_NOW) == 0) ;
	SetInterruptFlag(INTFLAG_AUDIO);
	TriggerInterrupt();
	if (dispatch_semaphore_wait(irq_done, dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC)) != 0)
		return;

	const uint32 info = ReadMacInt32(audio_data + adatStreamInfo);
	if (info == 0 || main_mute || speaker_mute)
		return;
	const int volume = main_volume * speaker_volume / MAX_VOLUME;
	const int n = std::min<uint32>(ReadMacInt32(info + scd_sampleCount), frames);
	const uint8 *src = Mac2HostAddr(ReadMacInt32(info + scd_buffer));
	const bool wide = AudioStatus.sample_size == 16;
	bool stereo = AudioStatus.channels == 2;
	// The mixer sometimes hands over mono 8-bit sound in a stereo stream
	if (stereo && ReadMacInt16(info + scd_numChannels) == 1 && ReadMacInt16(info + scd_sampleSize) == 8)
		stereo = false;
	for (int i = 0; i < n; i++)
		for (int c = 0; c < 2; c++) {
			const int at = stereo ? i * 2 + c : i;
			const int v = wide ? (int16)(src[at * 2] << 8 | src[at * 2 + 1]) : (src[at] - 128) * 256;
			out[i * 2 + c] = v * volume / MAX_VOLUME;
		}
}

static void queue_callback(void *, AudioQueueRef q, AudioQueueBufferRef b)
{
	fill((int16 *)b->mAudioData, b->mAudioDataBytesCapacity / 4);
	b->mAudioDataByteSize = b->mAudioDataBytesCapacity;
	if (!closing)
		AudioQueueEnqueueBuffer(q, b, 0, NULL);
}


/*
 *  Open and close
 */

static void close_audio(void)
{
	closing = true;
	if (queue)
		AudioQueueDispose(queue, true);
	queue = NULL;
	audio_open = false;
}

static bool open_audio(void)
{
	AudioStatus.sample_rate = audio_sample_rates[sample_rate_index];
	AudioStatus.sample_size = audio_sample_sizes[sample_size_index];
	AudioStatus.channels = audio_channel_counts[channel_count_index];

	AudioStreamBasicDescription f;
	memset(&f, 0, sizeof(f));
	f.mSampleRate = AudioStatus.sample_rate >> 16;
	f.mFormatID = kAudioFormatLinearPCM;
	f.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
	f.mBytesPerPacket = f.mBytesPerFrame = 4;
	f.mFramesPerPacket = 1;
	f.mChannelsPerFrame = 2;
	f.mBitsPerChannel = 16;
	audio_frames_per_block = 1024;
	closing = false;
	OSStatus err = AudioQueueNewOutput(&f, queue_callback, NULL, NULL, NULL, 0, &queue);
	for (int i = 0; i < BUFFERS && err == noErr; i++) {
		AudioQueueBufferRef b;
		err = AudioQueueAllocateBuffer(queue, audio_frames_per_block * 4, &b);
		if (err == noErr) {
			b->mAudioDataByteSize = b->mAudioDataBytesCapacity;
			memset(b->mAudioData, 0, b->mAudioDataByteSize);
			err = AudioQueueEnqueueBuffer(queue, b, 0, NULL);
		}
	}
	if (err == noErr)
		err = AudioQueueStart(queue, NULL);
	if (err != noErr) {
		printf("WARNING: No sound (%d)\n", (int)err);
		close_audio();
		return false;
	}
	audio_open = true;
	return true;
}

void CoreSoundResume(void)
{
	const AudioQueueRef q = queue;
	if (q && !closing)
		AudioQueueStart(q, NULL);
}

void AudioInit(void)
{
	audio_sample_rates.push_back(11025 << 16);
	audio_sample_rates.push_back(22050 << 16);
	audio_sample_rates.push_back(44100 << 16);
	audio_sample_sizes.push_back(8);
	audio_sample_sizes.push_back(16);
	audio_channel_counts.push_back(1);
	audio_channel_counts.push_back(2);
	sample_rate_index = 2;
	sample_size_index = channel_count_index = 1;
	AudioStatus.sample_rate = 44100 << 16;
	AudioStatus.sample_size = 16;
	AudioStatus.channels = 2;
	AudioStatus.mixer = 0;
	AudioStatus.num_sources = 0;
	audio_component_flags = cmpWantsRegisterMessage | kStereoOut | k16BitOut;
	if (PrefsFindBool("nosound"))
		return;
	irq_done = dispatch_semaphore_create(0);
	open_audio();
}

void AudioExit(void)
{
	close_audio();
}

void audio_enter_stream(void) {}
void audio_exit_stream(void) {}
void PlayStartupSound(void) {}

void AudioInterrupt(void)
{
	if (AudioStatus.mixer) {
		M68kRegisters r;
		r.a[0] = audio_data + adatStreamInfo;
		r.a[1] = AudioStatus.mixer;
		Execute68k(audio_data + adatGetSourceData, &r);
	} else
		WriteMacInt32(audio_data + adatStreamInfo, 0);
	dispatch_semaphore_signal(irq_done);
}


/*
 *  Settings. The indices are into audio_sample_rates[] and so on
 */

static bool set_format(int &index, int value)
{
	close_audio();
	index = value;
	return open_audio();
}

bool audio_set_sample_rate(int index) { return set_format(sample_rate_index, index); }
bool audio_set_sample_size(int index) { return set_format(sample_size_index, index); }
bool audio_set_channels(int index) { return set_format(channel_count_index, index); }

// Volumes have the left channel in the upper 16 bits. Both channels get the same here
static uint32 both(int volume) { return volume << 16 | volume; }
static int average(uint32 v) { return std::min<int>(((v >> 16) + (v & 0xffff)) / 2, MAX_VOLUME); }

bool audio_get_main_mute(void) { return main_mute; }
uint32 audio_get_main_volume(void) { return both(main_volume); }
bool audio_get_speaker_mute(void) { return speaker_mute; }
uint32 audio_get_speaker_volume(void) { return both(speaker_volume); }
void audio_set_main_mute(bool mute) { main_mute = mute; }
void audio_set_main_volume(uint32 vol) { main_volume = average(vol); }
void audio_set_speaker_mute(bool mute) { speaker_mute = mute; }
void audio_set_speaker_volume(uint32 vol) { speaker_volume = average(vol); }

#ifdef BEIGEBOX_SLEEP
void AudioDeviceState(SavedState &s)
{
	s.values(sample_rate_index, sample_size_index, channel_count_index, main_volume, speaker_volume, main_mute, speaker_mute);
	if (s.loading && s.ok && audio_open) {
		close_audio();
		open_audio();
	}
}
#endif
