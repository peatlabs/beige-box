/*
 *  ios_core.h - Between the old Mac (its own thread) and the app (the main thread)
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef IOS_CORE_H
#define IOS_CORE_H

#include <stdint.h>

/*
 *  For the app
 */

// Start the old Mac. Only once: it keeps too much in global variables to start again.
extern void CoreStart(const char *prefs_path);
extern void CoreSavePRAM(void);

// Bring 'pixels' (x, red, green, blue in a 32-bit word) up to date with the old Mac's
// screen. Returns false if nothing has changed since the last call. The pixels stay valid
// until the next call.
extern bool CoreScreen(const uint32_t *&pixels, int &width, int &height);

// The host's pointer, keyboard and trackpad. Mac key codes
extern void CorePointerMoved(int x, int y);
extern void CoreButton(int button, bool down);
extern void CorePressure(float pressure);	// 0 to 1: a pen moves the pointer. Less than 0: something else
extern void CoreScroll(int lines_down, int lines_right);
extern void CoreKey(int code, bool down);
extern bool CoreCancelMenu(void);			// Close a menu that stays open; false if there's none

// Pinching: does the program in front have commands to zoom? Then this presses their keys
extern bool CoreCanZoom(void);
extern void CoreZoom(bool in);
extern bool CoreCanDragPicture(int x, int y);	// Is that where holding Space gets Photoshop's hand tool?

extern void CoreSoundResume(void);			// After a phone call, for example

/*
 *  For the old Mac; the app has these. Any thread
 */

extern void AppWarning(const char *text);
extern void AppMacEnded(const char *error);	// The old Mac is gone. NULL = it was shut down
extern void AppMIDIReady(void);				// The ports are there

/*
 *  Within the core
 */

extern uint8_t *CoreFrameBuffer;			// In the old Mac's address space
extern const uint32_t CORE_FRAME_BUFFER_SIZE;

#endif
