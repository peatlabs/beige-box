/*
 *  disk_dmg.cpp - Compressed disk images of Mac OS X (.dmg, some .img), for reading
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

/*
 *  The disk is cut into chunks that are compressed one by one. Tables ("mish") say where they are,
 *  one table for each partition. They're in a property list near the end of the file, and in older
 *  files also as resources. The last 512 bytes ("koly") say where those are, but downloads exist
 *  in which they are broken; then the tables have to be searched for.
 */

#include "sysdeps.h"

#include <bzlib.h>
#include <sys/stat.h>
#include <zlib.h>

#include <algorithm>
#include <string>
#include <vector>

#include "disk_unix.h"

#define DEBUG 0
#include "debug.h"

typedef std::vector<uint8> bytes;

static const uint64 SECTOR = 512;
static const uint64 MAX_CHUNK = 16 * 1024 * 1024;
static const uint64 MAX_TABLES = 32 * 1024 * 1024;		// Near the end of the file

enum {
	CHUNK_ZERO = 0,
	CHUNK_RAW = 1,
	CHUNK_IGNORE = 2,
	CHUNK_ADC = 0x80000004,
	CHUNK_ZLIB = 0x80000005,
	CHUNK_BZIP2 = 0x80000006,
	CHUNK_COMMENT = 0x7ffffffe,
	CHUNK_END = 0xffffffff
};

struct dmg_chunk {
	uint32 type;
	uint64 start, size;			// On the disk, in bytes
	uint64 offset, length;		// In the file
};

static uint32 be32(const uint8 *p) { return (uint32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint64 be64(const uint8 *p) { return (uint64)be32(p) << 32 | be32(p + 4); }

static bool read_file(int fd, void *to, uint64 length, uint64 offset)
{
	uint8 *p = (uint8 *)to;
	while (length) {
		const ssize_t n = pread(fd, p, length, offset);
		if (n <= 0)
			return false;
		p += n;
		offset += n;
		length -= n;
	}
	return true;
}

// Apple Data Compression
static bool unpack_adc(const bytes &in, uint8 *out, size_t size)
{
	size_t i = 0, o = 0;
	while (o < size && i < in.size()) {
		const uint8 b = in[i++];
		if (b & 0x80) {
			const size_t n = (b & 0x7f) + 1;
			if (n > in.size() - i || n > size - o)
				return false;
			memcpy(out + o, &in[i], n);
			i += n;
			o += n;
			continue;
		}
		size_t n, back;
		if (b & 0x40) {
			if (in.size() - i < 2)
				return false;
			n = (b & 0x3f) + 4;
			back = (in[i] << 8 | in[i + 1]) + 1;
			i += 2;
		} else {
			if (in.size() - i < 1)
				return false;
			n = (b >> 2) + 3;
			back = ((b & 3) << 8 | in[i]) + 1;
			i++;
		}
		if (back > o || n > size - o)
			return false;
		for (; n; n--, o++)
			out[o] = out[o - back];
	}
	return o == size;
}

class disk_dmg : public disk_generic {
public:
	disk_dmg(int file) : fd(file), length(0), clock(0) {}
	virtual ~disk_dmg() { close(fd); }

	virtual bool is_read_only() { return true; }
	virtual size_t write(void *, loff_t, size_t) { return 0; }
	virtual loff_t size() { return length; }
	virtual size_t read(void *buf, loff_t offset, size_t n);

	status find_tables();

private:
	struct unpacked {
		size_t chunk;
		uint32 used;
		bytes data;
	};

	bool add_table(const uint8 *p, size_t size, uint64 base);
	bool tables_in_list(const std::string &s, uint64 base);
	bool tables_in_resources(const std::string &s, uint64 base);
	bool finish();
	const bytes *unpack(size_t chunk);

	int fd;
	uint64 length, file_size;
	std::vector<dmg_chunk> chunks;
	std::vector<unpacked> cache;
	uint32 clock;
};

bool disk_dmg::add_table(const uint8 *p, size_t size, uint64 base)
{
	if (size < 204 || memcmp(p, "mish", 4))
		return false;
	const uint64 first = be64(p + 8), data = be64(p + 24);
	const uint32 count = be32(p + 200);
	if (count > (size - 204) / 40)
		return false;
	for (uint32 i = 0; i < count; i++) {
		const uint8 *e = p + 204 + i * 40;
		const uint32 type = be32(e);
		if (type == CHUNK_END)
			break;
		if (type == CHUNK_COMMENT)
			continue;
		const uint64 start = first + be64(e + 8), sectors = be64(e + 16);
		if (sectors == 0)
			continue;
		if (start > (1ULL << 40) || sectors > (1ULL << 40))
			return false;
		dmg_chunk c = {type, start * SECTOR, sectors * SECTOR, base + data + be64(e + 24), be64(e + 32)};
		if (type != CHUNK_ZERO && type != CHUNK_IGNORE) {
			if (c.offset > file_size || c.length > file_size - c.offset)
				return false;
			if (type == CHUNK_RAW) {
				if (c.length < c.size)
					return false;
			} else if (type != CHUNK_ADC && type != CHUNK_ZLIB && type != CHUNK_BZIP2) {
				printf("WARNING: Disk image with unknown compression %08x\n", type);
				return false;
			} else if (c.size > MAX_CHUNK || c.length > MAX_CHUNK)
				return false;
		}
		chunks.push_back(c);
	}
	return true;
}

bool disk_dmg::tables_in_list(const std::string &s, uint64 base)
{
	const size_t from = s.find("<key>blkx</key>");
	const size_t to = from == s.npos ? s.npos : s.find("</array>", from);
	if (to == s.npos)
		return false;
	for (size_t at = from; (at = s.find("<data>", at)) < to; ) {
		at += 6;
		bytes table;
		uint32 bits = 0;
		int n = 0;
		for (; at < to && s[at] != '<'; at++) {
			static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
			const char *d = s[at] ? strchr(digits, s[at]) : NULL;
			if (d == NULL)
				continue;
			bits = bits << 6 | (uint32)(d - digits);
			if (++n % 4 != 1)
				table.push_back(bits >> (6 - 2 * ((n + 3) % 4)));
		}
		if (!add_table(table.data(), table.size(), base))
			return false;
	}
	return !chunks.empty();
}

bool disk_dmg::tables_in_resources(const std::string &s, uint64 base)
{
	for (size_t at = 4; (at = s.find("mish", at)) != s.npos; at += 4) {
		const uint8 *p = (const uint8 *)s.data() + at;
		const uint32 size = be32(p - 4);		// Of the resource
		if (size <= s.size() - at && !add_table(p, size, base))
			return false;
	}
	return !chunks.empty();
}

bool disk_dmg::finish()
{
	std::sort(chunks.begin(), chunks.end(), [](const dmg_chunk &a, const dmg_chunk &b) { return a.start < b.start; });
	for (size_t i = 1; i < chunks.size(); i++)
		if (chunks[i].start < chunks[i - 1].start + chunks[i - 1].size)
			return false;
	length = chunks.back().start + chunks.back().size;
	return true;
}

// UNKNOWN is another kind of file. INVALID is one that can't be read: the old Mac must not see it as
// a disk without a format, which it would offer to erase.
disk_generic::status disk_dmg::find_tables()
{
	struct stat st;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 1024)
		return DISK_UNKNOWN;
	file_size = st.st_size;

	uint8 start[2], koly[512];
	if (!read_file(fd, start, sizeof(start), 0) || !read_file(fd, koly, sizeof(koly), file_size - sizeof(koly)))
		return DISK_UNKNOWN;
	if (!memcmp(koly, "koly", 4)) {
		const uint64 base = be64(koly + 24);
		for (int list = 1; list >= 0; list--) {
			const uint64 offset = be64(koly + (list ? 216 : 40)), size = be64(koly + (list ? 224 : 48));
			if (size == 0 || size > MAX_TABLES || offset > file_size || size > file_size - offset)
				continue;
			std::string s(size, 0);
			if (!read_file(fd, &s[0], size, offset))
				return DISK_INVALID;
			chunks.clear();
			if (list ? tables_in_list(s, base) : tables_in_resources(s, base))
				return finish() ? DISK_VALID : DISK_INVALID;
		}
		return DISK_INVALID;
	}

	// Without its end. Does it begin with a compressed chunk?
	if (start[0] != 0x78 || (start[0] << 8 | start[1]) % 31)
		return DISK_UNKNOWN;
	const uint64 size = std::min<uint64>(file_size, MAX_TABLES);
	std::string s(size, 0);
	if (!read_file(fd, &s[0], size, file_size - size))
		return DISK_INVALID;
	const size_t list = s.rfind("<key>resource-fork</key>");
	return list != s.npos && tables_in_list(s.substr(list), 0) && finish() ? DISK_VALID : DISK_INVALID;
}

const bytes *disk_dmg::unpack(size_t chunk)
{
	size_t oldest = 0;
	for (size_t i = 0; i < cache.size(); i++) {
		if (cache[i].chunk == chunk) {
			cache[i].used = ++clock;
			return &cache[i].data;
		}
		if (cache[i].used < cache[oldest].used)
			oldest = i;
	}

	const dmg_chunk &c = chunks[chunk];
	bytes in(c.length), out(c.size);
	if (!read_file(fd, in.data(), c.length, c.offset))
		return NULL;
	bool ok;
	if (c.type == CHUNK_ZLIB) {
		uLongf n = c.size;
		ok = uncompress(out.data(), &n, in.data(), c.length) == Z_OK && n == c.size;
	} else if (c.type == CHUNK_BZIP2) {
		unsigned int n = c.size;
		ok = BZ2_bzBuffToBuffDecompress((char *)out.data(), &n, (char *)in.data(), c.length, 0, 0) == BZ_OK && n == c.size;
	} else
		ok = unpack_adc(in, out.data(), c.size);
	if (!ok) {
		printf("WARNING: Disk image is damaged at %llu\n", (unsigned long long)c.offset);
		return NULL;
	}
	if (cache.size() < 8) {
		oldest = cache.size();
		cache.push_back(unpacked());
	}
	cache[oldest].chunk = chunk;
	cache[oldest].used = ++clock;
	cache[oldest].data.swap(out);
	return &cache[oldest].data;
}

size_t disk_dmg::read(void *buf, loff_t offset, size_t n)
{
	if (offset < 0 || (uint64)offset >= length)
		return 0;
	n = std::min<uint64>(n, length - offset);
	uint8 *to = (uint8 *)buf;
	memset(to, 0, n);
	const uint64 end = offset + n;

	// The first chunk that ends after 'offset'
	size_t i = std::lower_bound(chunks.begin(), chunks.end(), (uint64)offset,
		[](const dmg_chunk &c, uint64 at) { return c.start + c.size <= at; }) - chunks.begin();
	for (; i < chunks.size() && chunks[i].start < end; i++) {
		const dmg_chunk &c = chunks[i];
		const uint64 from = std::max<uint64>(c.start, offset), upto = std::min<uint64>(c.start + c.size, end);
		if (c.type == CHUNK_ZERO || c.type == CHUNK_IGNORE)
			continue;
		if (c.type == CHUNK_RAW) {
			if (!read_file(fd, to + (from - offset), upto - from, c.offset + (from - c.start)))
				return 0;
			continue;
		}
		const bytes *data = unpack(i);
		if (data == NULL)
			return 0;
		memcpy(to + (from - offset), data->data() + (from - c.start), upto - from);
	}
	return n;
}

disk_generic::status disk_dmg_factory(const char *path, bool, disk_generic **disk)
{
	const int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return disk_generic::DISK_UNKNOWN;
	disk_dmg *d = new disk_dmg(fd);
	const disk_generic::status st = d->find_tables();
	if (st == disk_generic::DISK_VALID)
		*disk = d;
	else
		delete d;
	if (st == disk_generic::DISK_INVALID)
		printf("WARNING: Can't read disk image %s\n", path);
	return st;
}
