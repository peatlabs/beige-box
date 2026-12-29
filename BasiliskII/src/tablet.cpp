/*
 *  tablet.cpp - A graphics tablet with a pressure-sensitive pen, for old paint programs
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

/*
 *  Wacom's tablets came with a driver called ".Wacom". A program gets the address of a record from
 *  it (Status call 20), and looks there for the pen whenever it wants to. The pen also moves the
 *  mouse, and its tip is the mouse's button, as always.
 *
 *  There's no description of the record any more. These fields are the ones that Photoshop 4.0
 *  (the pressure) and Painter 6 (the position, too) use; the rest is 0. Painter looks every
 *  millisecond, and takes a sample if it's marked as new. Our tablet is as large as the screen.
 */

#include <atomic>

#include "sysdeps.h"
#include "cpu_emulation.h"
#include "main.h"
#include "macos_util.h"
#include "tablet.h"
#include "saved_state.h"

#define DEBUG 0
#include "debug.h"

enum {
	tabletPresent = 0x01,		// Byte, not 0
	tabletFlags = 0x03,			// Byte, 0x04: new sample (the program clears it), 0x08: new area
	tabletID = 0x24,			// 'TBLT'
	tabletTool = 0x28,			// Byte, 0x10: pen, 0x30: eraser
	tabletMaxPressure = 0x2a,	// Word
	tabletPen = 0x34,			// Byte, 0x80: pen with pressure
	tabletMinPressure = 0x35,	// Byte
	tabletButtons = 0x3a,		// Word
	tabletPressure = 0x3e,		// Word
	tabletTime = 0x40,			// Long, ticks
	tabletX = 0x44,				// Long
	tabletY = 0x48,				// Long
	tabletArea = 0x54,			// Words: left, top, right, bottom on the tablet
	tabletScreenArea = 0x5c,	// Words: the same on the screen
	SIZEOF_tablet = 0x100
};

static const int MAX_PRESSURE = 255;

static const uint8 driver[] = {
	// Driver header
	0x4c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x1a,								// Open() offset
	0x00, 0x34,								// Prime() offset
	0x00, 0x34,								// Control() offset
	0x00, 0x1e,								// Status() offset
	0x00, 0x1a,								// Close() offset
	0x06, '.', 'W', 'a', 'c', 'o', 'm', 0,

	// 1a: Open(), Close()
	0x70, 0x00,								//	moveq	#0,d0
	0x4e, 0x75,								//	rts

	// 1e: Status()
	0x70, 0xee,								//	moveq	#statusErr,d0
	0x0c, 0x68, 0x00, 0x14, 0x00, 0x1a,		//	cmp.w	#20,csCode(a0)
	0x66, 0x0e,								//	bne		IOReturn
	0x48, 0x7a, 0x00, 0x22,					//	pea		record(pc)
	0x21, 0x5f, 0x00, 0x1c,					//	move.l	(sp)+,csParam(a0)
	0x70, 0x00,								//	moveq	#0,d0
	0x60, 0x02,								//	bra		IOReturn

	// 34: Prime(), Control()
	0x70, 0x00,								//	moveq	#0,d0

	// 36: IOReturn
	0x32, 0x28, 0x00, 0x06,					//	move.w	ioTrap(a0),d1
	0x08, 0x01, 0x00, 0x09,					//	btst	#noQueueBit,d1
	0x67, 0x06,								//	beq		1
	0x31, 0x40, 0x00, 0x10,					//	move.w	d0,ioResult(a0)
	0x4e, 0x75,								//	rts
	0x20, 0x78, 0x08, 0xfc,					//1	move.l	jIODone,a0
	0x4e, 0xd0								//	jmp		(a0)

	// 4c: record
};

static uint32 record;						// Mac address, 0 = none
static std::atomic<int> new_pressure(-1);
static int old_pressure = -1;

void TabletInstall(uint32 pb)
{
	M68kRegisters r;
	record = 0;
	old_pressure = -1;

	// The driver and its record stay in the system heap
	r.d[0] = sizeof(driver) + SIZEOF_tablet;
	Execute68kTrap(0xa71e, &r);				// NewPtrSysClear()
	const uint32 code = r.a[0];
	if (code == 0)
		return;
	Host2Mac_memcpy(code, driver, sizeof(driver));

	// Any free place in the Unit Table will do, as programs look for the name
	const uint32 table = ReadMacInt32(0x11c);
	int unit = ReadMacInt16(0x1d2) - 1;
	while (unit >= 40 && ReadMacInt32(table + unit * 4) != 0)
		unit--;
	if (unit < 40)
		return;
	r.a[0] = code;
	r.d[0] = (uint32)~unit;
	Execute68kTrap(0xa43d, &r);				// DrvrInstallRsrvMem()
	r.a[0] = ReadMacInt32(ReadMacInt32(0x11c) + unit * 4);
	if (r.a[0] == 0)
		return;
	Execute68kTrap(0xa029, &r);				// HLock()
	const uint32 dce = ReadMacInt32(r.a[0]);
	WriteMacInt32(dce + dCtlDriver, code);
	WriteMacInt16(dce + dCtlFlags, (driver[0] << 8) + driver[1]);

	WriteMacInt32(pb + ioNamePtr, code + 0x12);
	r.a[0] = pb;
	Execute68kTrap(0xa000, &r);				// Open()

	record = code + sizeof(driver);
	WriteMacInt8(record + tabletPresent, 1);
	WriteMacInt32(record + tabletID, FOURCC('T','B','L','T'));
	WriteMacInt16(record + tabletMaxPressure, MAX_PRESSURE);
	WriteMacInt8(record + tabletMinPressure, 1);
	D(bug("Tablet driver %08x, unit %d, record %08x\n", code, unit, record));
}

void TabletPressure(float pressure)
{
	// Never 0 while the pen is used: programs take that for a mouse, and paint at full strength
	new_pressure = pressure < 0 ? -1 : 1 + (int)((pressure < 1 ? pressure : 1) * (MAX_PRESSURE - 1));
}

// Programs read it when they start, so it has to be right before the pen is used
static void update_area(void)
{
	const uint32 main_device = ReadMacInt32(0x8a4);
	if (main_device == 0 || main_device == 0xffffffff)
		return;
	const uint32 bounds = ReadMacInt32(main_device) + 34;		// gdRect
	const int height = ReadMacInt16(bounds + 4), width = ReadMacInt16(bounds + 6);
	if (width != (int)ReadMacInt16(record + tabletArea + 4) || height != (int)ReadMacInt16(record + tabletArea + 6)) {
		const int area[8] = {0, 0, width, height, 0, 0, width, height};
		for (int i = 0; i < 8; i++)
			WriteMacInt16(record + tabletArea + 2 * i, area[i]);
		WriteMacInt8(record + tabletFlags, ReadMacInt8(record + tabletFlags) | 0x08);
	}
}

bool TabletInterrupt(int x, int y, bool down)
{
	const int pressure = new_pressure;
	// The check is for the time between a restart and TabletInstall()
	if (record && ReadMacInt32(record + tabletID) == FOURCC('T','B','L','T')) {
		update_area();
		// A sample when the tip goes up or down, too: that's how Painter tells one stroke from the next
		const bool changed = pressure >= 0 && (x != (int32)ReadMacInt32(record + tabletX) || y != (int32)ReadMacInt32(record + tabletY) ||
			down != (ReadMacInt16(record + tabletButtons) != 0));
		if (pressure != old_pressure || changed) {
			WriteMacInt8(record + tabletPen, pressure < 0 ? 0 : 0x80);
			WriteMacInt8(record + tabletTool, pressure < 0 ? 0 : 0x10);
			WriteMacInt16(record + tabletButtons, pressure >= 0 && down);
			WriteMacInt16(record + tabletPressure, pressure < 0 ? 0 : pressure);
			WriteMacInt32(record + tabletTime, ReadMacInt32(0x16a));
			WriteMacInt32(record + tabletX, x);
			WriteMacInt32(record + tabletY, y);
			WriteMacInt8(record + tabletFlags, ReadMacInt8(record + tabletFlags) | 0x04);
			old_pressure = pressure;
		}
	}
	return pressure >= 0;
}


// Tablets go on sending while the pen is near. Painter needs that to notice when its tip goes up:
// it asks the Mac for the button, which may change a little after our sample
void TabletTick(void)
{
	if (new_pressure >= 0 && old_pressure >= 0 && record && ReadMacInt32(record + tabletID) == FOURCC('T','B','L','T')) {
		WriteMacInt32(record + tabletTime, ReadMacInt32(0x16a));
		WriteMacInt8(record + tabletFlags, ReadMacInt8(record + tabletFlags) | 0x04);
	}
}


#ifdef BEIGEBOX_SLEEP
void TabletState(SavedState &s)
{
	s.part(FOURCC('T','B','L','T'));
	s.values(record, old_pressure);
}
#endif
