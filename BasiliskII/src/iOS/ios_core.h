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
#include <string>
#include <vector>

struct MIDIBridge;

/*
 *  For the app
 */

// Start the old Mac, or wake it up. There's one at a time: wait for AppMacEnded(). It sleeps in
// the file 'sleep_path', which doesn't fit any more once a disk has changed, and is deleted when
// the old Mac shuts down. Main thread
extern void CoreStart(const char *prefs_path, const char *sleep_path, bool wake);
extern void CoreFree(void);					// Give back the memory of an old Mac that has ended
extern bool CoreCanWake(const char *sleep_path, const char *disk_folder);
extern std::vector<std::string> CoreSleepingDisks(const char *sleep_path);	// That have to stay the same for it, in the folder
extern void CoreSavePRAM(void);

// Put it to sleep. Then comes AppMacEnded(). This may take a moment, as the old Mac can't sleep
// in the middle of some things: CoreCancelSleep() gives up, and returns false if it's too late
extern void CoreSleep(void);
extern bool CoreCancelSleep(void);
extern bool CoreSleepAndWait(double seconds);	// Before the app ends. Returns false if it didn't work
extern void CoreRemember(void);				// Only write the file, in case iPadOS ends the app
extern void CoreRememberAgain(void);		// Every few seconds after that: if it has written to its disks since
extern void CoreTurnOff(void);				// Pull the plug

// Bring 'pixels' (x, red, green, blue in a 32-bit word) up to date with the old Mac's
// screen. Returns false if nothing has changed since the last call. The pixels stay valid
// until the next call.
extern bool CoreScreen(const uint32_t *&pixels, int &width, int &height);

extern uint32_t CorePixel(int x, int y);	// As CoreScreen() saw it last. 0 outside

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
extern void ArrowTick(void);
extern bool CoreShowsArrow(void);			// Is its pointer the arrow, and not a brush or the like?
extern bool CoreCanDragPicture(int x, int y);	// Is that where holding Space gets Photoshop's hand tool?

// The box in a title bar (to close, zoom or collapse the window) that's nearest to a place, no further
// away than 'reach'. Moves x and y to its middle. False if there's none
extern bool CoreTitleBox(int &x, int &y, int reach);

// Disk images can come and go while the old Mac runs. It takes about a second; AppWarning() if it
// doesn't work. Names are in the old Mac's characters (MacRoman)
struct CoreDisk {
	std::string name, path;
	bool can_eject;							// Not the one it started up from
};
extern std::vector<CoreDisk> CoreDisks(void);	// Those on its desktop
extern void CoreInsertDisk(const char *path, bool read_only);
extern void CoreEjectDisk(const char *path);

extern void CoreClipboard(void);			// The app is in front again: is there something new to paste?

extern void CoreSoundResume(void);			// After a phone call, for example
extern MIDIBridge *CoreMIDIPort(int port);	// 0 = modem, 1 = printer. NULL if there's none

/*
 *  For the old Mac; the app has these. Any thread
 */

extern void AppWarning(const char *text);
enum CoreEnd {CORE_SHUT_DOWN, CORE_ASLEEP, CORE_FAILED, CORE_DID_NOT_WAKE};
extern void AppMacEnded(CoreEnd how, const char *error);	// The old Mac is gone
extern void AppSleepFailed(const char *error);	// It goes on
extern void AppMIDIReady(void);				// The ports are there

/*
 *  Within the core
 */

extern uint8_t *CoreFrameBuffer;			// In the old Mac's address space
extern const uint32_t CORE_FRAME_BUFFER_SIZE;
extern void VideoFree(void);

// The app may call when the old Mac isn't there, or is just ending
struct CoreUse {
	CoreUse(void);
	~CoreUse();
	bool ok;
};

#endif
