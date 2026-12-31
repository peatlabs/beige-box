/*
 *  engine_ios.cpp - The emulator's side of engine_ios.h. Both emulators have this file
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include "engine_ios.h"

// This file doesn't include config.h, so this stays from one old Mac to the next
static const EngineApp *app;

#define CALL_APP(type, name, parameters, names) type name parameters { return app->name names; }
ENGINE_CALLS_APP(CALL_APP)

MIDIBridge *CoreMIDIPort(int port)
{
	return MIDIPortBridge[port];
}

#define ENTRY(type, name, parameters, names) &::name,
static const Engine engine = { ENGINE_FUNCTIONS(ENTRY) };

#ifdef BEIGEBOX_POWERPC
const Engine *EnginePowerPC(const EngineApp *a)
#else
const Engine *Engine68K(const EngineApp *a)
#endif
{
	app = a;
	return &engine;
}
