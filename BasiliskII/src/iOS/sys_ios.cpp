/*
 *  sys_ios.cpp - Disk images for iPadOS (it has no other disks)
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include "sysdeps.h"

#include <sys/file.h>
#include <sys/stat.h>
#include <atomic>
#include <mutex>
#include <string>

#include "cpu_emulation.h"
#include "macos_util.h"
#include "prefs.h"
#include "sys.h"
#include "disk_unix.h"
#include "disk.h"
#include "ios_core.h"

#define DEBUG 0
#include "debug.h"

extern disk_factory disk_dmg_factory, disk_rawcd_factory;

struct mac_file_handle {
	std::string name;
	int fd;					// -1 with a 'disk'
	bool read_only, is_cdrom, present;
	loff_t start_byte;		// Size of the file's header
	loff_t size;
	disk_generic *disk;
};


/*
 *  Inserting and ejecting while the old Mac runs
 */

static std::string quoted_name(const char *path)
{
	const std::string p = path;
	return "\u201c" + p.substr(p.rfind('/') + 1) + "\u201d";
}

static void insert_failed(const char *path, bool, const char *reason)
{
	AppWarning((quoted_name(path) + " could not be inserted. " + reason).c_str());
}

static void eject_failed(const char *path, int error)
{
	std::string why = "The old Mac could not let go of it.";
	if (error == DISK_EJECT_STARTUP)
		why = "The old Mac started up from it.";
	else if (error == DISK_EJECT_NO_ANSWER)
		why = "The old Mac is busy. Close menus and dialogs in it, and try again.";
	else if (error == fBsyErr)
		why = "Something on it is open in the old Mac. Quit the programs that use it, and try again.";
	AppWarning((quoted_name(path) + " could not be ejected. " + why).c_str());
}

std::vector<CoreDisk> CoreDisks(void)
{
	std::vector<CoreDisk> disks;
	for (const mounted_disk &d : DiskMountedDisks())
		disks.push_back(CoreDisk{d.name, d.path, d.can_eject});
	return disks;
}

/*
 *  Boxes in title bars. They are too small for a finger
 */

struct mac_box {
	int top, left, bottom, right;
	bool has(int x, int y) const {return y >= top && y < bottom && x >= left && x < right;}
};
struct title_bar {
	mac_box all;						// Of the window
	int bottom;							// Its contents start there
	bool active, can_close, can_zoom;
};
static std::vector<title_bar> title_bars;	// From front to back
static bool has_collapse_box = false;	// Mac OS 8
static std::atomic<bool> menu_open(false);
static std::mutex title_lock;

static uint32 pointer_at(uint32 addr)
{
#ifdef SHEEPSHAVER
	const uint32 ram = RAMBase;
#else
	const uint32 ram = RAMBaseMac;
#endif
	const uint32 p = ReadMacInt32(addr);
	return p && !(p & 1) && p >= ram && p < ram + RAMSize - 256 ? p : 0;
}

static mac_box region_box(uint32 addr)	// Of a handle to a region there
{
	const uint32 handle = pointer_at(addr), r = handle ? pointer_at(handle) : 0;
	if (r == 0)
		return {0, 0, 0, 0};
	return {(int16)ReadMacInt16(r + 2), (int16)ReadMacInt16(r + 4), (int16)ReadMacInt16(r + 6), (int16)ReadMacInt16(r + 8)};
}

static void look_for_title_bars(void)
{
	menu_open = ReadMacInt16(0xa26) != 0;	// TheMenu: it's highlighted
	std::vector<title_bar> list;
	bool any_active = false;
	uint32 w = pointer_at(0x9d6);		// WindowList
	for (int n = 0; w && n < 100; w = pointer_at(w + 144), n++) {
		if (!ReadMacInt8(w + 110))		// Not visible
			continue;
		title_bar t = {region_box(w + 114), region_box(w + 118).top, ReadMacInt8(w + 111) != 0, ReadMacInt8(w + 112) != 0, ReadMacInt8(w + 113) != 0};
		if (t.bottom <= t.all.top && t.all.bottom - t.all.top <= 30)
			t.bottom = t.all.bottom;	// Collapsed
		any_active |= t.active && t.bottom > t.all.top;
		list.push_back(t);
	}
	if (!list.empty() && !any_active)
		return;							// Another program has its turn, or the system with its list of programs
	std::lock_guard<std::mutex> lock(title_lock);
	title_bars.swap(list);
	has_collapse_box = ReadMacInt16(0x15a) >= 0x800;	// SysVersion
}

// Some themes have a red, a yellow and a green button on the left, like Mac OS X. The pointer may
// cover part of them
static bool has_light(int x, int y, bool red, bool green)
{
	int n = 0;
	for (int dy = -5; dy <= 5; dy++)
		for (int dx = -5; dx <= 5; dx++) {
			const uint32_t c = CorePixel(x + dx, y + dy);
			const int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
			n += (red ? r > b + 80 : r < g) && (green ? g > b + 80 : g + 80 < r);
		}
	return n >= 25;
}

bool CoreTitleBox(int &x, int &y, int reach)
{
	if (menu_open)
		return false;
	std::lock_guard<std::mutex> lock(title_lock);
	int best = reach + 1, best_x = 0, best_y = 0;
	for (size_t i = 0; i < title_bars.size(); i++) {
		const title_bar &t = title_bars[i];
		const int height = t.bottom - t.all.top;
		if (!t.active || height < 10 || height > 30)
			continue;
		if (y >= t.bottom + reach / 3)	// That's rather for something in the window
			continue;
		const int by = t.all.top + (height - 1) / 2;
		int boxes[3], n = 0;
		if (has_collapse_box && has_light(t.all.left + 34, by, true, true)) {
			for (int i = 0; i < 3; i++)
				if (i == 1 || has_light(t.all.left + 14 + 20 * i, by, i == 0, i == 2))
					boxes[n++] = t.all.left + 14 + 20 * i;
		} else {
			if (t.can_close)
				boxes[n++] = t.all.left + (has_collapse_box ? 10 : 14);
			if (has_collapse_box)
				boxes[n++] = t.all.right - 12;
			if (t.can_zoom)
				boxes[n++] = t.all.right - (has_collapse_box ? 28 : 15);
		}
		for (int b = 0; b < n; b++) {
			const int far = std::max(abs(boxes[b] - x), abs(by - y));
			if (far >= best)
				continue;
			bool covered = false;
			for (size_t j = 0; j < i; j++)
				covered |= title_bars[j].all.has(boxes[b], by) || title_bars[j].all.has(x, y);
			if (!covered) {
				best = far;
				best_x = boxes[b];
				best_y = by;
			}
		}
	}
	if (best > reach)
		return false;
	x = best_x;
	y = best_y;
	return true;
}

// Its pointer's picture is at $844
static std::atomic<bool> shows_arrow(false);

void ArrowTick(void)				// 60 times a second, in the old Mac's thread
{
	static const uint16 arrow[] = {0x4000, 0x6000, 0x7000, 0x7800, 0x7c00};	// After an empty row
	bool same = true;
	for (int i = 0; i < 5; i++)
		same = same && ReadMacInt16(0x846 + 2 * i) == arrow[i];
	shows_arrow = same;
	look_for_title_bars();
}

bool CoreShowsArrow(void) { return shows_arrow; }


void CoreInsertDisk(const char *path, bool read_only) { DiskInsertImage(path, read_only); }
void CoreEjectDisk(const char *path) { DiskEjectImage(path); }

void SysInit(void)
{
	DiskSetInsertFailedCallback(insert_failed);
	DiskSetEjectFailedCallback(eject_failed);
}

void SysExit(void) {}
void SysAddFloppyPrefs(void) {}
void SysAddDiskPrefs(void) {}
void SysAddCDROMPrefs(void) {}
void SysAddSerialPrefs(void) {}

void *Sys_open(const char *name, bool read_only, bool is_cdrom)
{
	if (is_cdrom || (!read_only && access(name, W_OK)))
		read_only = true;

	disk_generic *disk = NULL;
	disk_generic::status st = disk_sparsebundle_factory(name, read_only, &disk);
	if (st == disk_generic::DISK_UNKNOWN)
		st = disk_dmg_factory(name, read_only, &disk);
	if (st == disk_generic::DISK_UNKNOWN)
		st = disk_rawcd_factory(name, read_only, &disk);
	if (st == disk_generic::DISK_INVALID)
		return NULL;
	if (st == disk_generic::DISK_VALID)
		return new mac_file_handle{name, -1, disk->is_read_only(), is_cdrom, true, 0, disk->size(), disk};

	const int fd = open(name, (read_only ? O_RDONLY : O_RDWR) | O_CLOEXEC);
	if (fd < 0) {
		printf("WARNING: Cannot open %s (%s)\n", name, strerror(errno));
		return NULL;
	}
	if (!read_only && flock(fd, LOCK_EX | LOCK_NB) < 0 && errno == EWOULDBLOCK) {
		printf("WARNING: %s is in use\n", name);
		close(fd);
		return NULL;
	}
	mac_file_handle *fh = new mac_file_handle{name, fd, read_only, is_cdrom, true, 0, 0, NULL};
	const loff_t size = lseek(fd, 0, SEEK_END);
	uint8 header[256];
	if (pread(fd, header, sizeof(header), 0) == (ssize_t)sizeof(header)) {
		FileDiskLayout(size, header, fh->start_byte, fh->size);		// Is it a Disk Copy image?
		if (fh->start_byte && !IsDiskAt(fd, fh->start_byte) && IsDiskAt(fd, 0)) {
			fh->start_byte = 0;			// No, there's something extra at the end
			fh->size = size & ~(loff_t)0x1ff;
		}
	} else
		fh->size = size;
	return fh;
}

void Sys_close(void *arg)
{
	mac_file_handle *fh = (mac_file_handle *)arg;
	if (fh == NULL)
		return;
	delete fh->disk;
	if (fh->fd >= 0)
		close(fh->fd);
	delete fh;
}

size_t Sys_read(void *arg, void *buffer, loff_t offset, size_t length)
{
	mac_file_handle *fh = (mac_file_handle *)arg;
	if (fh == NULL)
		return 0;
	if (fh->disk)
		return fh->disk->read(buffer, offset, length);
	const ssize_t n = pread(fh->fd, buffer, length, offset + fh->start_byte);
	return n < 0 ? 0 : n;
}

size_t Sys_write(void *arg, void *buffer, loff_t offset, size_t length)
{
	mac_file_handle *fh = (mac_file_handle *)arg;
	if (fh == NULL || fh->read_only)
		return 0;
	if (fh->disk)
		return fh->disk->write(buffer, offset, length);
	const ssize_t n = pwrite(fh->fd, buffer, length, offset + fh->start_byte);
	return n < 0 ? 0 : n;
}

loff_t SysGetFileSize(void *arg)
{
	return arg ? ((mac_file_handle *)arg)->size : 0;
}

void SysEject(void *arg)
{
	mac_file_handle *fh = (mac_file_handle *)arg;
	if (fh && fh->is_cdrom)
		fh->present = false;
}

bool SysFormat(void *)
{
	return true;
}

bool SysIsReadOnly(void *arg)
{
	return arg ? ((mac_file_handle *)arg)->read_only : true;
}

bool SysIsSameFile(void *arg, const char *path)
{
	mac_file_handle *fh = (mac_file_handle *)arg;
	if (fh == NULL)
		return false;
	struct stat a, b;
	if (stat(path, &b))
		return false;
	// The file may have been moved, and another one put in its place
	return fh->fd < 0 ? fh->name == path : fstat(fh->fd, &a) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

bool SysIsFixedDisk(void *)
{
	return true;
}

bool SysIsDiskInserted(void *arg)
{
	return arg && ((mac_file_handle *)arg)->present;
}

void SysPreventRemoval(void *) {}
void SysAllowRemoval(void *) {}
bool SysCDReadTOC(void *, uint8 *) { return false; }
bool SysCDGetPosition(void *, uint8 *) { return false; }
bool SysCDPlay(void *, uint8, uint8, uint8, uint8, uint8, uint8) { return false; }
bool SysCDPause(void *) { return false; }
bool SysCDResume(void *) { return false; }
bool SysCDStop(void *, uint8, uint8, uint8) { return false; }
bool SysCDScan(void *, uint8, uint8, uint8, bool) { return false; }
void SysCDSetVolume(void *, uint8, uint8) {}
void SysCDGetVolume(void *, uint8 &left, uint8 &right) { left = right = 0; }
