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

// Its pointer's picture is at $844
static std::atomic<bool> shows_arrow(false);

void ArrowTick(void)				// 60 times a second, in the old Mac's thread
{
	static const uint16 arrow[] = {0x4000, 0x6000, 0x7000, 0x7800, 0x7c00};	// After an empty row
	bool same = true;
	for (int i = 0; i < 5; i++)
		same = same && ReadMacInt16(0x846 + 2 * i) == arrow[i];
	shows_arrow = same;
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
