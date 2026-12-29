/*
 *  sleep_ios.h - Between main_ios.cpp (each emulator has its own) and sleep_ios.cpp
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef SLEEP_IOS_H
#define SLEEP_IOS_H

class SavedState;

// In main_ios.cpp: save or load everything
extern void OldMacState(SavedState &s);

extern void SleepReset(const char *path);	// Before the next old Mac starts
extern const char *SleepWakeUp(void);		// Returns NULL, or for the user why it didn't work
extern bool SleepWorked(void);				// Is this old Mac in its file now?
extern void SleepForget(void);				// Delete the file

const uint64 SLEEP_SUM_START = 0xcbf29ce484222325ULL;
extern uint64 SleepSum(const uint8 *p, size_t size, uint64 sum = SLEEP_SUM_START);

#endif
