/*
 *  engine_ios.h - The app has two emulators: Basilisk II for 68K Macs, SheepShaver for Power Macs
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef ENGINE_IOS_H
#define ENGINE_IOS_H

#include "ios_core.h"
#include "midi_coremidi.h"
#include "midi_monitor.h"

/*
 *  Most of their functions have the same names, so each is in a framework of its own, which
 *  only shows the function at the end of this file. In the app, App/Engine.mm has all of these
 *  functions again, and they call the ones of the emulator it uses.
 */

// What the app calls: type, name, parameters, and the parameters' names
#define ENGINE_FUNCTIONS(F) \
	F(void, CoreStart, (const char *prefs_path, const char *sleep_path, bool wake), (prefs_path, sleep_path, wake)) \
	F(void, CoreFree, (void), ()) \
	F(bool, CoreCanWake, (const char *sleep_path, const char *disk_folder), (sleep_path, disk_folder)) \
	F(std::vector<std::string>, CoreSleepingDisks, (const char *sleep_path), (sleep_path)) \
	F(void, CoreSavePRAM, (void), ()) \
	F(void, CoreSleep, (void), ()) \
	F(bool, CoreCancelSleep, (void), ()) \
	F(bool, CoreSleepAndWait, (double seconds), (seconds)) \
	F(void, CoreRemember, (void), ()) \
	F(void, CoreRememberAgain, (void), ()) \
	F(void, CoreTurnOff, (void), ()) \
	F(bool, CoreScreen, (const uint32_t *&pixels, int &width, int &height), (pixels, width, height)) \
	F(void, CorePointerMoved, (int x, int y), (x, y)) \
	F(void, CoreButton, (int button, bool down), (button, down)) \
	F(void, CorePressure, (float pressure), (pressure)) \
	F(void, CoreScroll, (int lines_down, int lines_right), (lines_down, lines_right)) \
	F(void, CoreKey, (int code, bool down), (code, down)) \
	F(bool, CoreCancelMenu, (void), ()) \
	F(bool, CoreCanZoom, (void), ()) \
	F(void, CoreZoom, (bool in), (in)) \
	F(bool, CoreShowsArrow, (void), ()) \
	F(bool, CoreCanDragPicture, (int x, int y), (x, y)) \
	F(bool, CoreTitleBox, (int &x, int &y, int reach), (x, y, reach)) \
	F(std::vector<CoreDisk>, CoreDisks, (void), ()) \
	F(void, CoreInsertDisk, (const char *path, bool read_only), (path, read_only)) \
	F(void, CoreEjectDisk, (const char *path), (path)) \
	F(void, CoreClipboard, (void), ()) \
	F(void, CoreSoundResume, (void), ()) \
	F(void, MIDIPanic, (void), ()) \
	F(std::vector<MIDIHostPort>, MIDIBridgeHostPorts, (MIDIBridge *bridge, int direction), (bridge, direction)) \
	F(void, MIDIBridgeConnect, (MIDIBridge *bridge, int direction, int id, const char *name, bool on), (bridge, direction, id, name, on)) \
	F(const char *, MIDIBridgeName, (MIDIBridge *bridge), (bridge)) \
	F(MIDIBridge *, CoreMIDIPort, (int port), (port))

// What an emulator calls
#define ENGINE_CALLS_APP(F) \
	F(void, AppWarning, (const char *text), (text)) \
	F(void, AppMacEnded, (CoreEnd how, const char *error), (how, error)) \
	F(void, AppSleepFailed, (const char *error), (error)) \
	F(void, AppMIDIReady, (void), ())

#define ENGINE_POINTER(type, name, parameters, names) type (*name) parameters;
struct Engine { ENGINE_FUNCTIONS(ENGINE_POINTER) };
struct EngineApp { ENGINE_CALLS_APP(ENGINE_POINTER) };
#undef ENGINE_POINTER

#define ENGINE_EXPORT extern "C" __attribute__((visibility("default")))
ENGINE_EXPORT const Engine *Engine68K(const EngineApp *app);
ENGINE_EXPORT const Engine *EnginePowerPC(const EngineApp *app);

#endif
