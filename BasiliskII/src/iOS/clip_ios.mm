/*
 *  clip_ios.mm - Text on the clipboard, between iPadOS and the old Mac
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include "sysdeps.h"
#import <UIKit/UIKit.h>
#include "cpu_emulation.h"
#include "main.h"
#include "clip.h"
#include "ios_core.h"

#include <mutex>

#if !__has_feature(objc_arc)
#error "This file needs -fobjc-arc"
#endif

static const uint32 TYPE_TEXT = 0x54455854;

static std::mutex lock;					// For the next three
static NSInteger seen_change = -1;		// Of the iPad's clipboard, when we last looked
static NSData *new_text = nil;			// From there, on its way to the old Mac
static bool tell_program = false;		// The program in front should look at the clipboard

static bool we_put_this = false;

void ClipInit(void) {}

void ClipExit(void)
{
	std::lock_guard<std::mutex> l(lock);
	seen_change = -1;
	new_text = nil;
	tell_program = false;
	we_put_this = false;
}

// Returns the Mac address of a copy in the system heap, or 0
static uint32 copy_to_mac(const void *data, uint32 length)
{
	M68kRegisters r;
	r.d[0] = length;
	Execute68kTrap(0xa71e, &r);			// NewPtrSysClear()
	if (r.a[0])
		Host2Mac_memcpy(r.a[0], data, length);
	return r.a[0];
}

static void dispose(uint32 p)
{
	M68kRegisters r;
	r.a[0] = p;
	Execute68kTrap(0xa01f, &r);			// DisposePtr()
}

static void put_text(NSData *text)
{
	const uint32 n = (uint32)text.length;
	const uint32 a = copy_to_mac(text.bytes, n);
	if (a == 0)
		return;
	const uint8 proc[] = {
		0x59, 0x8f,						// subq.l	#4,sp
		0xa9, 0xfc,						// ZeroScrap()
		0x2f, 0x3c, uint8(n >> 24), uint8(n >> 16), uint8(n >> 8), uint8(n),	// move.l	#length,-(sp)
		0x2f, 0x3c, 'T', 'E', 'X', 'T',	// move.l	#type,-(sp)
		0x2f, 0x3c, uint8(a >> 24), uint8(a >> 16), uint8(a >> 8), uint8(a),	// move.l	#text,-(sp)
		0xa9, 0xfe,						// PutScrap()
		0x58, 0x8f,						// addq.l	#4,sp
		0x4e, 0x75						// rts
	};
	const uint32 p = copy_to_mac(proc, sizeof(proc));
	if (p) {
		M68kRegisters r;
		we_put_this = true;
		Execute68k(p, &r);
		we_put_this = false;
		dispose(p);
	}
	dispose(a);
}

// Is there anything new? iPadOS doesn't mind this question
static bool has_changed(void)
{
	UIPasteboard *board = UIPasteboard.generalPasteboard;
	const NSInteger change = board.changeCount;
	std::lock_guard<std::mutex> l(lock);
	if (change == seen_change)
		return false;
	seen_change = change;
	return board.hasStrings;			// If not, the old Mac keeps what it has
}

// iPadOS may ask the user whether that's all right, and this waits for the answer
static void read_text(bool tell)
{
	NSString *s = UIPasteboard.generalPasteboard.string;
	if (s.length == 0)
		return;
	s = [s stringByReplacingOccurrencesOfString:@"\r\n" withString:@"\r"];
	s = [s stringByReplacingOccurrencesOfString:@"\n" withString:@"\r"];
	NSData *text = [s dataUsingEncoding:NSMacOSRomanStringEncoding allowLossyConversion:YES];
	if (text.length == 0)
		return;
	std::lock_guard<std::mutex> l(lock);
	new_text = text;
	tell_program = tell;
}

static bool mac_started(void)
{
	return ReadMacInt32(0xcfc) == 0x574c5343;	// 'WLSC'
}

// The user comes back to the app, perhaps with something to paste
void CoreClipboard(void)
{
	if (has_changed())
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ read_text(true); });
}

// Many programs have a clipboard of their own, and look at the real one only when they come to the
// front. So say that the one in front has. 60 times a second, as an interrupt
void ClipTick(void)
{
	{
		std::lock_guard<std::mutex> l(lock);
		if (!tell_program || !mac_started())
			return;
		tell_program = false;
	}
	WriteMacInt16(0x968, ReadMacInt16(0x968) + 1);	// ScrapCount: some look at this first
	M68kRegisters r;
	r.a[0] = 15;						// osEvt
	r.d[0] = 0x01000003;				// Resume, and the clipboard has changed
	Execute68kTrap(0xa02f, &r);			// PostEvent()
}

// A program in the old Mac looks at the clipboard
void GetScrap(void **, uint32, int32)
{
	if (we_put_this || !mac_started())
		return;
	@autoreleasepool {
		if (has_changed())
			read_text(false);
		NSData *text;
		{
			std::lock_guard<std::mutex> l(lock);
			text = new_text;
			new_text = nil;
		}
		if (text)
			put_text(text);
	}
}

void ZeroScrap() {}

// A program in the old Mac copies something
void PutScrap(uint32 type, void *scrap, int32 length)
{
	if (we_put_this || type != TYPE_TEXT || length <= 0)
		return;
	@autoreleasepool {
		NSData *text = [NSData dataWithBytes:scrap length:length];
		NSString *s = [[NSString alloc] initWithData:text encoding:NSMacOSRomanStringEncoding];
		UIPasteboard *board = UIPasteboard.generalPasteboard;
		board.string = [s stringByReplacingOccurrencesOfString:@"\r" withString:@"\n"];
		std::lock_guard<std::mutex> l(lock);
		seen_change = board.changeCount;	// Or it would come back
		new_text = nil;
	}
}
