/*
 *  tablet.h - A graphics tablet with a pressure-sensitive pen, for old paint programs
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef TABLET_H
#define TABLET_H

// In the old Mac's thread
extern void TabletInstall(uint32 pb);	// While the old Mac starts, with a parameter block to use
// Before mouse events, with the pointer's place on the screen. Returns whether the pen moves it
extern bool TabletInterrupt(int x, int y, bool down);
extern void TabletTick(void);			// 60 times a second

// In any thread: 0 to 1, or less than 0 when something else moves the pointer
extern void TabletPressure(float pressure);

#endif
