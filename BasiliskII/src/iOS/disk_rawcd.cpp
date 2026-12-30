/*
 *  disk_rawcd.cpp - Images with everything that's in a CD's sectors (.bin, some .img), for reading
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

/*
 *  A sector is 2352 bytes: 12 to find its start, 4 with its position and mode, 8 more in mode 2,
 *  2048 of data, and codes to repair errors. Some images add 96 bytes from the subchannels. Only
 *  the data at the start of the CD can be read here; audio tracks after it are left out.
 */

#include "sysdeps.h"

#include <sys/stat.h>

#include <algorithm>

#include "disk_unix.h"

static const size_t DATA = 2048;
static const uint8 SYNC[12] = {0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0};

class disk_rawcd : public disk_generic {
public:
	disk_rawcd(int file) : fd(file), sector(0), skip(0), count(0) {}
	virtual ~disk_rawcd() { close(fd); }

	virtual bool is_read_only() { return true; }
	virtual size_t write(void *, loff_t, size_t) { return 0; }
	virtual loff_t size() { return count * DATA; }
	virtual size_t read(void *buf, loff_t offset, size_t length);

	bool find_layout();

private:
	bool is_data(loff_t i)
	{
		uint8 h[16];
		return pread(fd, h, sizeof(h), i * sector) == (ssize_t)sizeof(h) && !memcmp(h, SYNC, sizeof(SYNC));
	}

	int fd;
	size_t sector, skip;		// Bytes in the file, and those before the data
	loff_t count;
};

bool disk_rawcd::find_layout()
{
	struct stat st;
	uint8 h[16];
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || pread(fd, h, sizeof(h), 0) != (ssize_t)sizeof(h) ||
		memcmp(h, SYNC, sizeof(SYNC)) || (h[15] != 1 && h[15] != 2))
		return false;
	skip = h[15] == 2 ? 24 : 16;

	sector = 2352;
	if (!is_data(1)) {
		sector = 2352 + 96;
		if (!is_data(1))
			return false;
	}
	// Audio has no such marks, and there's no data after it
	loff_t data = 1, end = st.st_size / sector;
	while (end - data > 1) {
		const loff_t middle = data + (end - data) / 2;
		if (is_data(middle))
			data = middle;
		else
			end = middle;
	}
	count = data + 1;
	return true;
}

size_t disk_rawcd::read(void *buf, loff_t offset, size_t length)
{
	if (offset < 0 || offset >= size())
		return 0;
	length = std::min<loff_t>(length, size() - offset);

	// Many sectors at once: reading them one by one is slow
	uint8 raw[16 * (2352 + 96)];
	uint8 *to = (uint8 *)buf;
	size_t done = 0;
	while (done < length) {
		const loff_t first = (offset + done) / DATA;
		size_t from = (offset + done) % DATA;
		const size_t n = std::min<size_t>(16, (from + length - done + DATA - 1) / DATA);
		const ssize_t got = pread(fd, raw, n * sector, first * sector);
		for (size_t i = 0; i < n; i++, from = 0) {
			const size_t part = std::min(DATA - from, length - done);
			if (got < (ssize_t)(i * sector + skip + from + part))
				return done;
			memcpy(to + done, raw + i * sector + skip + from, part);
			done += part;
		}
	}
	return done;
}

disk_generic::status disk_rawcd_factory(const char *path, bool, disk_generic **disk)
{
	const int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return disk_generic::DISK_UNKNOWN;
	disk_rawcd *d = new disk_rawcd(fd);
	if (!d->find_layout()) {
		delete d;
		return disk_generic::DISK_UNKNOWN;
	}
	*disk = d;
	return disk_generic::DISK_VALID;
}
