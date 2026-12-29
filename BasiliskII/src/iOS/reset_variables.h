/*
 *  reset_variables.h - Puts the emulator's variables back for the next old Mac (see config.h)
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef RESET_VARIABLES_H
#define RESET_VARIABLES_H

#include <dlfcn.h>
#include <mach-o/getsect.h>
#include <vector>

// The first time, it remembers them
static void reset_variables(void)
{
	static const char *const names[2] = {"__oldmac_data", "__oldmac_bss"};
	static uint8 *begin[2];
	static unsigned long size[2];
	static std::vector<uint8> original[2];
	Dl_info info;
	if (begin[0] == NULL && dladdr((void *)reset_variables, &info))
		for (int i = 0; i < 2; i++) {
			begin[i] = getsectiondata((const struct mach_header_64 *)info.dli_fbase, "__DATA", names[i], &size[i]);
			assert(begin[i]);
			original[i].assign(begin[i], begin[i] + size[i]);
		}
	else {
		VideoFree();
		for (int i = 0; i < 2; i++)
			memcpy(begin[i], original[i].data(), size[i]);
	}
}

#endif
