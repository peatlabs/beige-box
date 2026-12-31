/*
 *  Engine.mm - Beige Box for iPad: passes calls on to the emulator in use (see engine_ios.h)
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#import "App.h"
#include <atomic>
#include "engine_ios.h"

#define ENTRY(type, name, parameters, names) &::name,
static const EngineApp app = { ENGINE_CALLS_APP(ENTRY) };

// The one that runs, or ran last. The app also calls when there's no old Mac, and either will do then
static const Engine *engine(const Engine *next = NULL)
{
	static std::atomic<const Engine *> now(Engine68K(&app));
	if (next)
		now = next;
	return now;
}

void EngineUse(BOOL powerpc)
{
	const Engine *before = engine(), *next = powerpc ? EnginePowerPC(&app) : Engine68K(&app);
	if (before == next)
		return;
	engine(next);
	before->CoreFree();			// Or the iPad would have to hold two old Macs' memory
}

#define PASS_ON(type, name, parameters, names) type name parameters { return engine()->name names; }
ENGINE_FUNCTIONS(PASS_ON)
