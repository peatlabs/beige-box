/*
 *  sleep_ios.cpp - The old Mac's sleep file, for both emulators
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#define BEIGEBOX_KEEPS_VARIABLES		// So those here are set again in SleepReset()
#include "sysdeps.h"

#include <dispatch/dispatch.h>
#include <sys/stat.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#include "cpu_emulation.h"
#include "cdrom.h"
#include "disk.h"
#include <mutex>

#include "main.h"
#include "prefs.h"
#include "ios_core.h"
#include "saved_state.h"
#include "sleep_ios.h"

static const uint32 SLEEP_FILE = FOURCC('B','B','z','z');
static const uint32 SLEEP_VERSION = 3;		// To be changed with everything in saved_state.h

struct disk_stamp {
	std::string name;			// See SleepShortPath()
	int64 size, seconds, nanoseconds;
};

enum {NOTHING, SLEEP, REMEMBER, TURN_OFF};
static std::atomic<int> request(NOTHING);
volatile bool SleepWanted = false;
static std::string sleep_path;
static std::mutex remembered_lock;
static std::vector<disk_stamp> remembered;	// The disks when its memory was last written
static bool slept = false;
static dispatch_queue_t files(void)			// So that they are written and deleted in order
{
	static dispatch_queue_t queue = dispatch_queue_create("Sleep files", DISPATCH_QUEUE_SERIAL);
	return queue;
}
static dispatch_semaphore_t asleep = NULL;	// Somebody waits for the file

uint64 SleepSum(const uint8 *p, size_t size, uint64 s)
{
	for (size_t i = 0; i < size; i++)
		s = (s ^ p[i]) * 0x100000001b3ULL;
	return s;
}

// The folder with the disk images. The shared folder is in it, and may have some, too
static std::string disk_folder(void)
{
	const char *shared = PrefsFindString("extfs");
	const std::string s = shared ? shared : "";
	return s.substr(0, s.rfind('/') + 1);
}

std::string SleepShortPath(const std::string &path)
{
	const std::string folder = disk_folder();
	return folder.size() && path.compare(0, folder.size(), folder) == 0 ? path.substr(folder.size()) : path;
}

std::string SleepFullPath(const std::string &path)
{
	return path.empty() || path[0] == '/' ? path : disk_folder() + path;
}

static bool get_stamp(const std::string &path, disk_stamp &d)
{
	struct stat st;
	if (stat(path.c_str(), &st))
		return false;
	d.name = SleepShortPath(path);
	d.size = st.st_size;
	d.seconds = st.st_mtimespec.tv_sec;
	d.nanoseconds = st.st_mtimespec.tv_nsec;
	return true;
}

// The file starts with the state of the disks: if anything else writes to them, what the
// old Mac remembers of them is wrong, and it would destroy them
static void disk_state(SavedState &s, std::vector<disk_stamp> &disks)
{
	s.same(SLEEP_FILE);
	s.same(SLEEP_VERSION);
	uint32 count = disks.size();
	s.value(count);
	if (s.loading) {
		disks.clear();
		if (count > 1000)
			s.ok = false;
	}
	for (uint32 i = 0; i < count && s.ok; i++) {
		disk_stamp d = {"", 0, 0, 0};
		if (!s.loading)
			d = disks[i];
		s.text(d.name);
		s.values(d.size, d.seconds, d.nanoseconds);
		if (s.loading)
			disks.push_back(d);
	}
}

static bool disks_fit(const std::vector<disk_stamp> &disks, const std::string &folder)
{
	for (const disk_stamp &d : disks) {
		disk_stamp now;
		if (!get_stamp(d.name[0] == '/' ? d.name : folder + "/" + d.name, now) || now.size != d.size ||
			now.seconds != d.seconds || now.nanoseconds != d.nanoseconds)
			return false;
	}
	return true;
}

static bool read_file(const std::string &path, std::string &data, size_t most)
{
	const int fd = open(path.c_str(), O_RDONLY);
	if (fd < 0)
		return false;
	struct stat st;
	bool ok = fstat(fd, &st) == 0;
	if (ok) {
		data.resize(std::min<size_t>(st.st_size, most));
		size_t at = 0;
		while (at < data.size()) {
			const ssize_t n = read(fd, &data[at], data.size() - at);
			if (n <= 0)
				break;
			at += n;
		}
		ok = at == data.size();
	}
	close(fd);
	return ok;
}

// Never leaves half a file
static bool write_file(const std::string &path, const std::string &data)
{
	const std::string part = path + ".part";
	const int fd = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return false;
	size_t at = 0;
	while (at < data.size()) {
		const ssize_t n = write(fd, data.data() + at, data.size() - at);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		at += n;
	}
	const bool ok = at == data.size() && fsync(fd) == 0;
	if (close(fd) == 0 && ok && rename(part.c_str(), path.c_str()) == 0)
		return true;
	unlink(part.c_str());
	return false;
}

bool CoreCanWake(const char *path, const char *disk_folder)
{
	std::string data;
	std::vector<disk_stamp> disks;
	if (!read_file(path, data, 64 * 1024))
		return false;
	SavedState s(data);
	disk_state(s, disks);
	return s.ok && disks_fit(disks, disk_folder);
}

std::vector<std::string> CoreSleepingDisks(const char *path)
{
	std::string data;
	std::vector<disk_stamp> disks;
	std::vector<std::string> names;
	if (!read_file(path, data, 64 * 1024))
		return names;
	SavedState s(data);
	disk_state(s, disks);
	for (const disk_stamp &d : disks)
		if (s.ok)
			names.push_back(d.name);
	return names;
}

static std::vector<std::string> disk_paths(void)
{
	std::vector<std::string> paths;
	// Not those that were ejected: they may change, or go away
	for (const std::string &path : DiskImagesInUse())
		paths.push_back(path);
	for (const cdrom_image &c : CDROMImages())
		paths.push_back(c.path);
	return paths;
}

// Reasons are for the user
const char *SleepWakeUp(void)
{
	std::string data;
	std::vector<disk_stamp> disks;
	if (!read_file(sleep_path, data, SIZE_MAX))
		return "Its sleep file can't be read.";
	SavedState s(data);
	disk_state(s, disks);
	if (!s.ok)
		return "It was put to sleep by another version of Beige Box.";
	if (!disks_fit(disks, disk_folder()))
		return "One of its disks has changed since it went to sleep.";
	OldMacState(s);
	if (!s.finished())
		return "It was put to sleep by another version of Beige Box, or with other settings.";
	return NULL;
}

// Between two instructions
void SleepNow(bool outermost)
{
	int what = request;
	if (what == NOTHING || (what != TURN_OFF && !outermost))
		return;
	if (!request.compare_exchange_strong(what, NOTHING))
		return;
	SleepWanted = false;
	if (what == TURN_OFF)
		QuitEmulator();

	// The stamps below have to be of the files that it really uses
	const std::string moved = DiskImageMoved();
	if (!moved.empty()) {
		if (what == SLEEP)
			AppSleepFailed(("Its disk “" + moved.substr(moved.rfind('/') + 1) + "” was moved, deleted or replaced while it was running. "
				"Put it back, or shut the old Mac down in its Special menu. If the disk was deleted, copy what you need to the shared folder first.").c_str());
		return;
	}
	std::vector<disk_stamp> disks;
	bool ok = true;
	for (const std::string &path : disk_paths()) {
		disk_stamp d;
		if (what == SLEEP) {
			const int fd = open(path.c_str(), O_RDONLY);
			if (fd >= 0) {
				fsync(fd);
				close(fd);
			}
		}
		ok &= get_stamp(path, d);
		disks.push_back(d);
	}
	__block SavedState s;
	s.data.reserve(RAMSize + CORE_FRAME_BUFFER_SIZE / 2);
	SerialPause();
	disk_state(s, disks);
	OldMacState(s);
	ok &= s.ok;

	if (what == REMEMBER) {
		SerialGoOn();
		const std::string path = sleep_path;
		{
			std::lock_guard<std::mutex> l(remembered_lock);
			remembered = disks;
		}
		if (ok)
			dispatch_async(files(), ^{ write_file(path, s.data); });
		return;
	}
	if (ok) {
		__block bool written = false;
		dispatch_sync(files(), ^{ written = write_file(sleep_path, s.data); });
		ok = written;
	}
	if (ok) {
		slept = true;
		ExtFSCloseForks();
		if (asleep)
			dispatch_semaphore_signal(asleep);
		QuitEmulator();
	}
	SerialGoOn();
	AppSleepFailed("Beige Box could not write its memory to a file. Is the iPad full?");
}

static void ask_for(int what)
{
	CoreUse use;
	if (!use.ok)
		return;
	request = what;
	SleepWanted = true;
	TriggerInterrupt();			// So that it looks
}

void CoreSleep(void) { ask_for(SLEEP); }
void CoreTurnOff(void) { ask_for(TURN_OFF); }

// Not instead of something that it's still being asked for
void CoreRemember(void)
{
	CoreUse use;
	int what = NOTHING;
	if (!use.ok || !request.compare_exchange_strong(what, REMEMBER))
		return;
	SleepWanted = true;
	TriggerInterrupt();
}

static bool same_stamps(const std::vector<disk_stamp> &a, const std::vector<disk_stamp> &b)
{
	bool same = a.size() == b.size();
	for (size_t i = 0; same && i < a.size(); i++)
		same = a[i].size == b[i].size && a[i].seconds == b[i].seconds && a[i].nanoseconds == b[i].nanoseconds;
	return same;
}

// The old Mac goes on while music plays, for example. Once it writes to a disk, what was
// remembered doesn't fit any more. Wait until it's done writing
void CoreRememberAgain(void)
{
	static std::vector<disk_stamp> before;
	std::vector<disk_stamp> last, now;
	{
		std::lock_guard<std::mutex> l(remembered_lock);
		last = remembered;
	}
	for (const disk_stamp &d : last) {
		disk_stamp n;
		if (!get_stamp(SleepFullPath(d.name), n))
			return;
		now.push_back(n);
	}
	if (!same_stamps(now, last) && same_stamps(now, before))
		CoreRemember();
	before = now;
}

bool CoreCancelSleep(void)
{
	int what = SLEEP;
	return request.compare_exchange_strong(what, NOTHING);
}

bool CoreSleepAndWait(double seconds)
{
	asleep = dispatch_semaphore_create(0);
	{
		CoreUse use;
		if (!use.ok)
			return true;
	}
	CoreSleep();
	return dispatch_semaphore_wait(asleep, dispatch_time(DISPATCH_TIME_NOW, seconds * NSEC_PER_SEC)) == 0;
}


/*
 *  For main_ios.cpp
 */

void SleepReset(const char *path)
{
	SleepWanted = false;
	request = NOTHING;
	slept = false;
	sleep_path = path;
}

bool SleepWorked(void) { return slept; }

void SleepForget(void)
{
	dispatch_sync(files(), ^{ unlink(sleep_path.c_str()); });
}
