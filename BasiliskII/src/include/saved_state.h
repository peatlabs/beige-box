/*
 *  saved_state.h - Putting the running old Mac to sleep, in a file, and waking it up again
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef SAVED_STATE_H
#define SAVED_STATE_H

#ifdef BEIGEBOX_SLEEP

#include <algorithm>
#include <string>
#include <type_traits>
#include <vector>
#include "macos_util.h"		// FOURCC

/*
 *  Each part of the emulator has one function that both saves and loads its variables, so that
 *  the two can't disagree. The old Mac's memory comes first: some parts look at it when they
 *  load. Host pointers, files, threads and times on the host's clock mean nothing later on,
 *  so those parts make new ones.
 *
 *  This is for an old Mac that has just been set up with the same settings, and only between
 *  two instructions of the outermost Execute68k(): there's nothing on the host's stack then.
 */

class SavedState {
public:
	SavedState(void) : loading(false), ok(true), at(0) {}
	explicit SavedState(std::string &saved) : loading(true), ok(true), at(0) {data.swap(saved);}

	const bool loading;
	bool ok;				// Set to false if what was saved doesn't fit
	std::string data;

	void bytes(void *p, size_t size)
	{
		if (!loading)
			data.append((const char *)p, size);
		else if (ok && size <= data.size() - at) {
			memcpy(p, data.data() + at, size);
			at += size;
		} else
			ok = false;
	}

	template <class T> void value(T &v)
	{
		static_assert(std::is_trivially_copyable<T>::value, "Save its parts instead");
		bytes((void *)&v, sizeof(v));
	}
	template <class... T> void values(T &... v) {(value(v), ...);}

	void text(std::string &s)
	{
		uint32 size = s.size();
		value(size);
		if (loading) {
			if (!ok || size > data.size() - at) {
				ok = false;
				return;
			}
			s.assign(size, 0);
		}
		bytes(&s[0], size);
	}

	template <class T> void list(std::vector<T> &v)
	{
		uint32 count = v.size();
		value(count);
		if (loading) {
			if (!ok || count > (data.size() - at) / sizeof(T)) {
				ok = false;
				return;
			}
			v.resize(count);
		}
		for (uint32 i = 0; i < count; i++)
			value(v[i]);
	}

	// Something that has to be the same now as it was then
	template <class T> void same(const T &v)
	{
		T saved = v;
		value(saved);
		if (saved != v)
			ok = false;
	}

	void part(uint32 name) {same(name);}
	bool finished(void) const {return ok && at == data.size();}

private:
	size_t at;
};

// The app's folder has another path after an update: files are saved with their path within it
extern std::string SleepShortPath(const std::string &path);
extern std::string SleepFullPath(const std::string &path);

extern void CPUState(SavedState &s);
extern void FPUState(SavedState &s);
extern void TimerState(SavedState &s);
extern void MicrosecondsState(SavedState &s);
extern void ADBState(SavedState &s);
extern void SonyState(SavedState &s);
extern void DiskState(SavedState &s);
extern void CDROMState(SavedState &s);
extern void SCSIState(SavedState &s);
extern void ExtFSState(SavedState &s);
extern void SerialState(SavedState &s);
extern void EtherState(SavedState &s);
extern void EtherDeviceState(SavedState &s);
extern void AudioState(SavedState &s);
extern void AudioDeviceState(SavedState &s);
extern void VideoState(SavedState &s);
extern void VideoDeviceState(SavedState &s);
extern void VIAState(SavedState &s);
extern void SCCState(SavedState &s);
extern void HostMenusState(SavedState &s);
extern void LowLaunchState(SavedState &s);
extern void StickyMenusState(SavedState &s);
extern void ScrollState(SavedState &s);
extern void ModernLookState(SavedState &s);
extern void TabletState(SavedState &s);

extern void SerialPause(void);			// Before saving. The next one is for going on after that
extern void SerialGoOn(void);
extern void ExtFSCloseForks(void);		// The old Mac won't do it any more

// Called between two instructions if the host wants something: it may not return
extern volatile bool SleepWanted;
extern void SleepNow(bool outermost);

#endif
#endif
