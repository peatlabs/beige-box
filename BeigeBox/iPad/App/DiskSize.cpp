/*
 *  DiskSize.cpp - Makes disk images larger
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

/*
 *  An HFS disk has at most 65535 allocation blocks, so a larger disk needs larger blocks, and all
 *  files a new place. Every fork is written in one piece. The catalog's records keep their size,
 *  so it stays as it is, except for where the forks are: IDs, dates, icons and aliases stay valid.
 */

#include "DiskSize.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>
#include <vector>

typedef std::vector<uint8_t> Bytes;

static const uint32_t SECTOR = 512;
static const uint32_t MAX_BLOCKS = 65535;
static const uint32_t EXTENTS_FILE = 3, CATALOG_FILE = 4, BAD_BLOCKS_FILE = 5;
static const uint8_t DATA_FORK = 0, RESOURCE_FORK = 0xff;

// In the volume's header, the master directory block
enum { VOL_BITMAP = 14, VOL_NEXT_BLOCK = 16, VOL_BLOCKS = 18, VOL_BLOCK_SIZE = 20, VOL_CLUMP = 24, VOL_START = 28,
	VOL_FREE = 34, VOL_EXTENTS_CLUMP = 74, VOL_CATALOG_CLUMP = 78, VOL_EMBEDDED = 124, VOL_EXTENTS = 130, VOL_CATALOG = 146 };
// In a tree's first node
enum { TREE_DEPTH = 14, TREE_ROOT = 16, TREE_RECORDS = 20, TREE_FIRST_LEAF = 24, TREE_LAST_LEAF = 28, TREE_NODE_SIZE = 32,
	TREE_NODES = 36, TREE_FREE = 40, TREE_MAP = 0xf8 };
static const uint32_t FIRST_MAP_SIZE = 256, MAP_SIZE = 494;	// Bytes in the first node and in map nodes
// In a file's catalog record
enum { FILE_ID = 20, FILE_CLUMP = 72, FILE_RECORD_SIZE = 102 };
static const struct { uint8_t kind; int first, length, extents; } FORKS[] = {
	{DATA_FORK, 24, 26, 74}, {RESOURCE_FORK, 34, 36, 86}
};

static void check(bool ok, const char *what)
{
	if (!ok)
		throw std::runtime_error(what);
}

static const char DAMAGED[] = "The disk is damaged. Start the old Mac up and let Disk First Aid repair it first.";

static uint32_t get16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static uint32_t get32(const uint8_t *p) { return get16(p) << 16 | get16(p + 2); }
static void put16(uint8_t *p, uint32_t v) { p[0] = v >> 8; p[1] = v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v); }

struct File {
	int fd;
	File(const char *path, int flags) : fd(open(path, flags | O_CLOEXEC, 0644)) { check(fd >= 0, strerror(errno)); }
	~File() { close(fd); }
	void read(uint64_t at, uint8_t *p, size_t n) {
		while (n) {
			const ssize_t r = pread(fd, p, n, at);
			if (r < 0 && errno == EINTR)
				continue;
			check(r >= 0, strerror(errno));
			check(r > 0, DAMAGED);
			p += r; at += r; n -= r;
		}
	}
	void write(uint64_t at, const uint8_t *p, size_t n) {
		while (n) {
			const ssize_t r = pwrite(fd, p, n, at);
			if (r < 0 && errno == EINTR)
				continue;
			check(r > 0, strerror(errno));
			p += r; at += r; n -= r;
		}
	}
	uint64_t size(void) {
		struct stat st;
		check(fstat(fd, &st) == 0, strerror(errno));
		return st.st_size;
	}
};

struct Extent { uint32_t first, count; };
struct Fork { std::vector<Extent> extents; uint32_t length; };
struct Record { size_t key, data, end; };		// Where they are in the tree

struct Volume {
	File file;
	uint64_t size;
	uint8_t boot[1024], header[SECTOR];
	uint32_t blocks, block_size, start;
	Bytes extents, catalog;
	std::map<std::tuple<uint8_t, uint32_t, uint32_t>, std::vector<Extent>> more;	// By fork, file and position
	std::vector<Record> records;

	Volume(const char *path) : file(path, O_RDONLY), size(file.size())
	{
		file.read(0, boot, sizeof(boot));
		file.read(sizeof(boot), header, sizeof(header));
		check(get16(header) == 0x4244 && get16(header + VOL_EMBEDDED) != 0x482b, "This isn't a Mac OS Standard disk.");
		blocks = get16(header + VOL_BLOCKS);
		block_size = get32(header + VOL_BLOCK_SIZE);
		start = get16(header + VOL_START);
		check(block_size && block_size % SECTOR == 0 && uint64_t(start) * SECTOR + uint64_t(blocks) * block_size <= size, DAMAGED);

		extents = tree(fork(0, EXTENTS_FILE, header + VOL_EXTENTS + 4, get32(header + VOL_EXTENTS)));
		for (const Record &r : leaves(extents)) {
			const uint8_t *k = &extents[r.key];
			check(k[0] == 7 && r.end - r.data >= 12, DAMAGED);
			check(get32(k + 2) != BAD_BLOCKS_FILE, "The disk has bad blocks.");
			more[std::make_tuple(k[1], get32(k + 2), get16(k + 6))] = extents_at(&extents[r.data]);
		}
		catalog = tree(fork(DATA_FORK, CATALOG_FILE, header + VOL_CATALOG + 4, get32(header + VOL_CATALOG)));
		records = leaves(catalog);
	}

	static std::vector<Extent> extents_at(const uint8_t *p)
	{
		std::vector<Extent> v;
		for (int i = 0; i < 3; i++)
			if (get16(p + 4 * i + 2))
				v.push_back({get16(p + 4 * i), get16(p + 4 * i + 2)});
		return v;
	}

	Fork fork(uint8_t kind, uint32_t id, const uint8_t *first, uint32_t length)
	{
		Fork f = {extents_at(first), length};
		uint32_t have = 0;
		size_t i = 0;
		for (;;) {
			for (; i < f.extents.size(); i++) {
				check(f.extents[i].first + f.extents[i].count <= blocks, DAMAGED);
				have += f.extents[i].count;
			}
			if (uint64_t(have) * block_size >= length)
				return f;
			auto next = more.find(std::make_tuple(kind, id, have));
			check(next != more.end() && next->second.size(), DAMAGED);
			f.extents.insert(f.extents.end(), next->second.begin(), next->second.end());
		}
	}

	Fork fork(const uint8_t *record, int i)
	{
		return fork(FORKS[i].kind, get32(record + FILE_ID), record + FORKS[i].extents, get32(record + FORKS[i].length));
	}

	void read(const Fork &f, uint64_t at, uint8_t *p, size_t n)
	{
		for (const Extent &e : f.extents) {
			const uint64_t whole = uint64_t(e.count) * block_size;
			if (at < whole && n) {
				const size_t part = std::min<uint64_t>(whole - at, n);
				file.read(uint64_t(start) * SECTOR + uint64_t(e.first) * block_size + at, p, part);
				p += part; n -= part; at = 0;
			} else
				at -= std::min(at, whole);
		}
		check(n == 0, DAMAGED);
	}

	Bytes tree(const Fork &f)
	{
		check(f.length >= SECTOR && f.length % SECTOR == 0 && f.length <= 256 << 20, DAMAGED);
		Bytes t(f.length);
		read(f, 0, t.data(), t.size());
		check(t[8] == 1 && get16(&t[TREE_NODE_SIZE]) == SECTOR && get32(&t[TREE_NODES]) == t.size() / SECTOR, DAMAGED);
		return t;
	}

	static std::vector<Record> leaves(const Bytes &t)
	{
		std::vector<Record> v;
		const uint32_t nodes = t.size() / SECTOR;
		uint32_t seen = 0;
		for (uint32_t n = get32(&t[TREE_FIRST_LEAF]); n; n = get32(&t[size_t(n) * SECTOR])) {
			check(n < nodes && ++seen < nodes, DAMAGED);
			const size_t node = size_t(n) * SECTOR;
			const uint32_t count = get16(&t[node + 10]);
			check(t[node + 8] == 0xff && count <= (SECTOR - 16) / 2, DAMAGED);
			for (uint32_t i = 0; i < count; i++) {
				const uint32_t from = get16(&t[node + SECTOR - 2 - 2 * i]), to = get16(&t[node + SECTOR - 4 - 2 * i]);
				check(from >= 14 && from < to && to <= SECTOR - 2 * (count + 1), DAMAGED);
				uint32_t data = from + 1 + t[node + from];
				data += data & 1;
				check(data <= to, DAMAGED);
				v.push_back({node + from, node + data, node + to});
			}
		}
		check(v.size() == get32(&t[TREE_RECORDS]), DAMAGED);
		return v;
	}

	// NULL if it isn't a file
	static const uint8_t *file_record(const Bytes &t, const Record &r)
	{
		if (r.end == r.data || t[r.data] != 2)
			return NULL;
		check(r.end - r.data >= FILE_RECORD_SIZE, DAMAGED);
		return &t[r.data];
	}
};

static std::vector<uint32_t> map_nodes(const Bytes &t)
{
	std::vector<uint32_t> v;
	for (uint32_t n = get32(&t[0]); n; n = get32(&t[size_t(n) * SECTOR])) {
		check(n < t.size() / SECTOR && v.size() < 1000 && t[size_t(n) * SECTOR + 8] == 2, DAMAGED);
		v.push_back(n);
	}
	return v;
}

// Its file is a whole number of blocks. The nodes that come with it are free
static void resize_tree(Bytes &t, uint64_t size)
{
	const uint32_t old_nodes = t.size() / SECTOR, nodes = size / SECTOR;
	check(nodes <= (FIRST_MAP_SIZE + map_nodes(t).size() * MAP_SIZE) * 8, "The disk's catalog can't get larger.");
	t.resize(size);
	put32(&t[TREE_NODES], nodes);
	put32(&t[TREE_FREE], get32(&t[TREE_FREE]) + nodes - old_nodes);
}

// No fork is in more than three pieces now, so this tree has no records
static void empty_tree(Bytes &t)
{
	const std::vector<uint32_t> maps = map_nodes(t);
	std::set<uint32_t> used(maps.begin(), maps.end());
	used.insert(0);
	for (uint32_t n = 0; n < t.size() / SECTOR; n++)
		if (!used.count(n))
			memset(&t[size_t(n) * SECTOR], 0, SECTOR);
	put16(&t[TREE_DEPTH], 0);
	for (int field : {TREE_ROOT, TREE_RECORDS, TREE_FIRST_LEAF, TREE_LAST_LEAF})
		put32(&t[field], 0);
	put32(&t[TREE_FREE], t.size() / SECTOR - used.size());
	memset(&t[TREE_MAP], 0, FIRST_MAP_SIZE);
	for (uint32_t n : maps)
		memset(&t[size_t(n) * SECTOR + 14], 0, MAP_SIZE);
	for (uint32_t n : used) {
		uint32_t byte = n / 8;
		size_t at = TREE_MAP + byte;
		if (byte >= FIRST_MAP_SIZE) {
			byte -= FIRST_MAP_SIZE;
			at = size_t(maps.at(byte / MAP_SIZE)) * SECTOR + 14 + byte % MAP_SIZE;
		}
		t[at] |= 0x80 >> n % 8;
	}
}

struct Progress {
	std::function<bool(double)> tell;
	uint64_t done, all;
	void add(uint64_t n) {
		done += n;
		check(!tell || tell(all ? std::min(1.0, double(done) / all) : 1), "Stopped.");
	}
};

static const size_t CHUNK = 1 << 20;

static void write_larger(Volume &v, const char *to, uint64_t size, Progress &progress)
{
	const uint32_t bitmap = get16(v.header + VOL_BITMAP);
	uint32_t bs = v.block_size, blocks, start;
	while (size / bs > MAX_BLOCKS) {			// Apple's disk checkers count the whole disk, too
		uint32_t larger = SECTOR;
		while (larger <= bs)
			larger *= 2;
		bs = larger;
	}
	blocks = size / bs;
	for (int i = 0; i < 3; i++) {
		start = bitmap + (blocks + 4095) / 4096;
		blocks = (size - uint64_t(start + 2) * SECTOR) / bs;
	}
	auto round_up = [bs](uint64_t n) { return (n + bs - 1) / bs * bs; };

	File out(to, O_RDWR | O_CREAT | O_TRUNC);
	check(ftruncate(out.fd, size) == 0, strerror(errno));
	uint32_t used = 0;
	auto place = [&](uint64_t length) {
		const Extent e = {used, uint32_t(round_up(length) / bs)};
		check(e.count <= blocks - used, "The files don't fit on the larger disk.");
		used += e.count;
		return e.count ? e : Extent{0, 0};
	};
	auto offset = [&](const Extent &e) { return uint64_t(start) * SECTOR + uint64_t(e.first) * bs; };
	auto set_extents = [](uint8_t *p, const Extent &e) { memset(p, 0, 12); put16(p, e.first); put16(p + 2, e.count); };

	Bytes extents = v.extents, catalog = v.catalog, buffer(CHUNK);
	resize_tree(extents, round_up(extents.size()));
	empty_tree(extents);
	resize_tree(catalog, round_up(catalog.size()));
	const Extent extents_place = place(extents.size()), catalog_place = place(catalog.size());

	for (const Record &r : v.records) {
		const uint8_t *old = Volume::file_record(v.catalog, r);
		if (!old)
			continue;
		uint8_t *record = &catalog[r.data];
		for (int i = 0; i < 2; i++) {
			const Fork f = v.fork(old, i);
			const Extent e = place(f.length);
			for (uint64_t at = 0; at < f.length; at += CHUNK) {
				const size_t n = std::min<uint64_t>(CHUNK, f.length - at);
				v.read(f, at, buffer.data(), n);
				out.write(offset(e) + at, buffer.data(), n);
				progress.add(n);
			}
			put16(record + FORKS[i].first, 0);
			put32(record + FORKS[i].length + 4, e.count * bs);
			set_extents(record + FORKS[i].extents, e);
		}
		if (get16(record + FILE_CLUMP) % bs)
			put16(record + FILE_CLUMP, 0);			// The disk's
	}
	out.write(offset(extents_place), extents.data(), extents.size());
	out.write(offset(catalog_place), catalog.data(), catalog.size());

	uint8_t header[SECTOR];
	memcpy(header, v.header, SECTOR);
	put16(header + VOL_NEXT_BLOCK, used < blocks ? used : 0);
	put16(header + VOL_BLOCKS, blocks);
	put32(header + VOL_BLOCK_SIZE, bs);
	put32(header + VOL_CLUMP, std::max<uint32_t>(get32(header + VOL_CLUMP) / bs, 1) * bs);
	put16(header + VOL_START, start);
	put16(header + VOL_FREE, blocks - used);
	put32(header + VOL_EXTENTS_CLUMP, round_up(get32(header + VOL_EXTENTS_CLUMP)));
	put32(header + VOL_CATALOG_CLUMP, round_up(get32(header + VOL_CATALOG_CLUMP)));
	put32(header + VOL_EXTENTS, extents.size());
	set_extents(header + VOL_EXTENTS + 4, extents_place);
	put32(header + VOL_CATALOG, catalog.size());
	set_extents(header + VOL_CATALOG + 4, catalog_place);

	Bytes map((start - bitmap) * SECTOR);
	for (uint32_t i = 0; i < used; i++)
		map[i / 8] |= 0x80 >> i % 8;
	out.write(0, v.boot, sizeof(v.boot));
	out.write(sizeof(v.boot), header, SECTOR);
	out.write(uint64_t(bitmap) * SECTOR, map.data(), map.size());
	out.write(size - 2 * SECTOR, header, SECTOR);			// The spare one
	check(fcntl(out.fd, F_FULLFSYNC) == 0 || fsync(out.fd) == 0, strerror(errno));
}

// Reads both as if they were strangers
static void compare(Volume &a, Volume &b, Progress &progress)
{
	static const char DIFFERENT[] = "The larger disk isn't the same as the old one.";
	check(a.records.size() == b.records.size(), DIFFERENT);
	Bytes x(CHUNK), y(CHUNK);
	for (size_t i = 0; i < a.records.size(); i++) {
		const Record &r = a.records[i], &s = b.records[i];
		check(r.end - r.key == s.end - s.key && r.data - r.key == s.data - s.key, DIFFERENT);
		const uint8_t *f = Volume::file_record(a.catalog, r), *g = Volume::file_record(b.catalog, s);
		check(!memcmp(&a.catalog[r.key], &b.catalog[s.key], (f ? r.data : r.end) - r.key), DIFFERENT);
		if (!f)
			continue;
		check(g != NULL, DIFFERENT);
		static const int same[][2] = {{0, 24}, {26, 30}, {36, 40}, {44, 72}, {98, 102}};
		for (auto &part : same)
			check(!memcmp(f + part[0], g + part[0], part[1] - part[0]), DIFFERENT);
		for (int j = 0; j < 2; j++) {
			const Fork p = a.fork(f, j), q = b.fork(g, j);
			for (uint64_t at = 0; at < p.length; at += CHUNK) {
				const size_t n = std::min<uint64_t>(CHUNK, p.length - at);
				a.read(p, at, x.data(), n);
				b.read(q, at, y.data(), n);
				check(!memcmp(x.data(), y.data(), n), DIFFERENT);
				progress.add(n);
			}
		}
	}
}

bool DiskCanGrow(const char *path)
{
	try {
		uint8_t h[SECTOR];
		File f(path, O_RDONLY);
		f.read(1024, h, sizeof(h));
		return get16(h) == 0x4244 && get16(h + VOL_EMBEDDED) != 0x482b;
	} catch (const std::exception &) {
		return false;
	}
}

std::string DiskGrow(const char *from, const char *to, uint64_t size, std::function<bool(double)> tell)
{
	try {
		Volume old(from);
		size -= size % SECTOR;
		check(size > old.size, "The new size has to be larger.");
		Progress progress = {tell, 0, 0};
		for (const Record &r : old.records)
			if (const uint8_t *f = Volume::file_record(old.catalog, r))
				progress.all += 2 * (uint64_t(get32(f + FORKS[0].length)) + get32(f + FORKS[1].length));
		write_larger(old, to, size, progress);
		Volume larger(to);
		compare(old, larger, progress);
		return "";
	} catch (const std::exception &e) {
		return e.what();
	}
}
