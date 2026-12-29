/*
 *  config.h - What iPadOS has, for the PowerPC emulator
 *
 *  Beige Box (C) 2026, based on SheepShaver (C) 1997-2008 Christian Bauer and Marc Hellwig
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef BEIGEBOX_IOS_PPC_CONFIG_H
#define BEIGEBOX_IOS_PPC_CONFIG_H

#define BEIGEBOX_KEEPS_VARIABLES 1
#include "../../../BasiliskII/src/iOS/config.h"

// Not here yet
#undef BEIGEBOX_SLEEP

#define EMULATED_PPC 1

// The PowerPC's arithmetic uses these
#define HAVE_FENV_H 1
#define HAVE_CEIL 1
#define HAVE_CEILF 1
#define HAVE_EXP2 1
#define HAVE_EXP2F 1
#define HAVE_FLOOR 1
#define HAVE_FLOORF 1
#define HAVE_LOG2 1
#define HAVE_LOG2F 1
#define HAVE_LRINT 1
#define HAVE_ROUND 1
#define HAVE_ROUNDF 1
#define HAVE_TRUNC 1
#define HAVE_TRUNCF 1

// The old Mac's 4 GB are somewhere in the app's memory: address 0 isn't free on iPadOS
#define BEIGEBOX_GUEST_MEMORY 1

#endif
