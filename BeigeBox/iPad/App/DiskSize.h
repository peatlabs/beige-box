/*
 *  DiskSize.h - Makes disk images larger
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef DISK_SIZE_H
#define DISK_SIZE_H

#include <stdint.h>
#include <functional>
#include <string>

// Whether it's a plain image of an HFS disk, without partitions
bool DiskCanGrow(const char *path);

// Writes a larger disk with the same files to a new file, reads both again and compares them.
// progress gets 0 to 1 and returns false to stop. Returns what went wrong, or nothing
std::string DiskGrow(const char *from, const char *to, uint64_t size, std::function<bool(double)> progress);

#endif
