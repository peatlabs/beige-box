/*
 *  beigebox_guest.cpp - Beige Box inside a Power Mac: alert volume, screen size, Coherence, scrolling, menus
 *
 *  The same as Basilisk II's video.cpp and slot_rom.cpp do, where it's explained. The
 *  old Mac calls our GetNextEvent filter through its 68K emulator, so 68K code will do.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include "sysdeps.h"
#include "cpu_emulation.h"
#include "main.h"
#include "emul_op.h"
#include "prefs.h"
#include "thunks.h"
#include "video.h"
#include "disk.h"
#include "scroll_wheel.h"
#include "slot_rom.h"
#include "sticky_menus.h"
#include "host_menus.h"
#include "appearance_theme.h"

#define DEBUG 0
#include "debug.h"

static const uint32 jGNEFilter = 0x29a;
static const uint32 MainDevice = 0x8a4;
static const uint32 DeskCPat = 0xcd8;

// GetNextEvent filter: the host puts the next filter's address (or 0) on the stack
static uint16 filter_code[] = {
	0x4878, 0,					// pea (entry).w        see VideoResizeTick()
	M68K_EMUL_OP_BEIGEBOX_GNE,	//                      puts the next filter's address (or 0) there
	0x4a97,						// tst.l (sp)
	0x6702,						// beq.s +2
	0x4e75,						// rts
	0x588f,						// addq.l #4,sp
	0x4e75						// rts
};

// a0 = GDHandle, d1 = mode, d2 = depth mode; returns d0 = OSErr
static const uint16 resize_code[] = {
	0x2f02,						// move.l d2,-(sp)      depth mode, passed by address   (sp+4)
	0x42a7,						// clr.l -(sp)          displayState handle             (sp)
	0x2448,						// movea.l a0,a2
	0x2601,						// move.l d1,d3
	0x558f,						// subq.l #2,sp         OSErr result
	0x486f, 0x0002,				// pea 2(sp)            &displayState
	0x303c, 0x0206,				// move.w #$0206,d0     DMBeginConfigureDisplays
	0xabeb,						// _DisplayDispatch
	0x301f,						// move.w (sp)+,d0
	0x6634,						// bne.s done
	0x558f,						// subq.l #2,sp         OSErr result
	0x2f0a,						// move.l a2,-(sp)      theDevice
	0x2f03,						// move.l d3,-(sp)      mode
	0x486f, 0x000e,				// pea 14(sp)           &depthMode
	0x42a7,						// clr.l -(sp)          reserved
	0x2f2f, 0x0012,				// move.l 18(sp),-(sp)  displayState
	0x303c, 0x0a11,				// move.w #$0a11,d0     DMSetDisplayMode
	0xabeb,						// _DisplayDispatch
	0x3f1f,						// move.w (sp)+,-(sp)
	0x558f,						// subq.l #2,sp         OSErr result
	0x2f2f, 0x0004,				// move.l 4(sp),-(sp)   displayState
	0x303c, 0x0207,				// move.w #$0207,d0     DMEndConfigureDisplays
	0xabeb,						// _DisplayDispatch
	0x548f,						// addq.l #2,sp
	0xa937,						// _DrawMenuBar
	0x2f38, 0x09d6,				// move.l WindowList,-(sp)
	0x2f38, 0x09ee,				// move.l GrayRgn,-(sp)
	0xa90d,						// _PaintBehind
	0x301f,						// move.w (sp)+,d0      DMSetDisplayMode's result
	0x508f,						// done: addq.l #8,sp
	0x4e75						// rts
};

// Returns d0 = PixPatHandle in the key color, made in the system heap
static const uint16 new_desk_code[] = {
	0x2f38, 0x0118,				// move.l TheZone,-(sp)
	0x21f8, 0x02a6, 0x0118,		// move.l SysZone,TheZone
	0x42a7,						// clr.l -(sp)
	0xaa07,						// _NewPixPat
	0x245f,						// movea.l (sp)+,a2
	0x2f0a,						// move.l a2,-(sp)
	0x487a, 0x000c,				// pea color(pc)
	0xaa0d,						// _MakeRGBPat
	0x21df, 0x0118,				// move.l (sp)+,TheZone
	0x200a,						// move.l a2,d0
	0x4e75,						// rts
	COHERENCE_KEY_RED * 0x101, COHERENCE_KEY_GREEN * 0x101, COHERENCE_KEY_BLUE * 0x101
};

// a0 = PixPatHandle; returns d0 = a copy in the system heap
static const uint16 copy_desk_code[] = {
	0x2648,						// movea.l a0,a3
	0x2f38, 0x0118,				// move.l TheZone,-(sp)
	0x21f8, 0x02a6, 0x0118,		// move.l SysZone,TheZone
	0x42a7,						// clr.l -(sp)
	0xaa07,						// _NewPixPat
	0x245f,						// movea.l (sp)+,a2
	0x2f0b,						// move.l a3,-(sp)
	0x2f0a,						// move.l a2,-(sp)
	0xaa09,						// _CopyPixPat
	0x21df, 0x0118,				// move.l (sp)+,TheZone
	0x200a,						// move.l a2,d0
	0x4e75						// rts
};

// a0 = PixPatHandle
static const uint16 set_desk_code[] = {
	0x2f08,						// move.l a0,-(sp)
	0xaa47,						// _SetDeskCPat (also repaints the desktop)
	0x4e75						// rts
};

// d3 = new volume; returns d0 = OSErr, d2 = volume before. Only changes full volume
static const uint16 alert_volume_code[] = {
	0x598f,						// subq.l #4,sp         volume
	0x204f,						// movea.l sp,a0
	0x558f,						// subq.l #2,sp         OSErr result
	0x2f08,						// move.l a0,-(sp)      &volume
	0x203c, 0x0224, 0x0018,		// move.l #$02240018,d0 GetSysBeepVolume
	0xa800,						// _SoundDispatch
	0x301f,						// move.w (sp)+,d0
	0x241f,						// move.l (sp)+,d2
	0x4a40,						// tst.w d0
	0x6616,						// bne.s done
	0x0c82, 0x0100, 0x0100,		// cmpi.l #$01000100,d2
	0x650e,						// bcs.s done
	0x558f,						// subq.l #2,sp         OSErr result
	0x2f03,						// move.l d3,-(sp)
	0x203c, 0x0228, 0x0018,		// move.l #$02280018,d0 SetSysBeepVolume
	0xa800,						// _SoundDispatch
	0x301f,						// move.w (sp)+,d0
	0x4e75						// done: rts
};

// Scrolling with the host's wheel or trackpad (see scroll_wheel.cpp). In place of
// TrackControl() while we click a scroll bar's arrow
static const uint16 track_control_code[] = {
	M68K_EMUL_OP_BEIGEBOX_TRACK, //                    d0 = times to call a0 (0 = go on to it), d1 = part
	0x4a40,						// tst.w d0
	0x6602,						// bne.s +2
	0x4ed0,						// jmp (a0)             the old TrackControl
	0x48e7, 0x1830,				// movem.l d3-d4/a2-a3,-(sp)
	0x3600,						// move.w d0,d3
	0x3801,						// move.w d1,d4
	0x2448,						// movea.l a0,a2        actionProc
	0x266f, 0x001c,				// movea.l 28(sp),a3    theControl
	0x200a,						// move.l a2,d0
	0x670a,						// beq.s done
	0x2f0b,						// loop: move.l a3,-(sp)
	0x3f04,						// move.w d4,-(sp)
	0x4e92,						// jsr (a2)
	0x5343,						// subq.w #1,d3
	0x66f6,						// bne.s loop
	0x3f44, 0x0020,				// done: move.w d4,32(sp)  result
	0x4cdf, 0x0c18,				// movem.l (sp)+,d3-d4/a2-a3
	0x205f,						// movea.l (sp)+,a0     return address
	0x4fef, 0x000c,				// lea 12(sp),sp        drop the parameters
	0x4ed0						// jmp (a0)
};

// In place of GetMouse(), at the same time
static const uint16 get_mouse_code[] = {
	M68K_EMUL_OP_BEIGEBOX_MOUSE, //                    d0 = 0: go on to a0
	0x4a40,						// tst.w d0
	0x6602,						// bne.s +2
	0x4ed0,						// jmp (a0)             the old GetMouse
	0x205f,						// movea.l (sp)+,a0     return address
	0x588f,						// addq.l #4,sp         drop the parameter
	0x4ed0						// jmp (a0)
};

// a2 = ControlHandle, a3 = its window, d3 = point; returns d3 = part code
static const uint16 test_control_code[] = {
	0x598f,						// subq.l #4,sp
	0x204f,						// movea.l sp,a0
	0x2f08,						// move.l a0,-(sp)
	0xa874,						// _GetPort
	0x2f0b,						// move.l a3,-(sp)
	0xa873,						// _SetPort
	0x558f,						// subq.l #2,sp         result
	0x2f0a,						// move.l a2,-(sp)
	0x2f03,						// move.l d3,-(sp)
	0xa966,						// _TestControl
	0x361f,						// move.w (sp)+,d3
	0xa873,						// _SetPort             (the one from before)
	0x4e75						// rts
};

// In front of MenuSelect() and PopUpMenuSelect() (see sticky_menus.cpp)
static const uint16 menu_select_code[] = {
	0x7000 | STICKY_MENU_BAR,	// moveq #kind,d0
	M68K_EMUL_OP_BEIGEBOX_MENU,
	0x4ed0						// jmp (a0)
};
static const uint16 popup_select_code[] = {
	0x7000 | STICKY_POPUP,		// moveq #kind,d0
	M68K_EMUL_OP_BEIGEBOX_MENU,
	0x4ed0						// jmp (a0)
};

// When the item was chosen in the host's menu bar (see host_menus.cpp): d0 = result
static const uint16 menu_chosen_code[] = {
	0x205f,						// movea.l (sp)+,a0
	0x588f,						// addq.l #4,sp         startPt
	0x2e80,						// move.l d0,(sp)
	0x4ed0						// jmp (a0)
};

// The same for one of the system's own menus: the system does it, the program gets 0.
// Not with Execute68k(), as this may switch to another program
static const uint16 system_menu_code[] = {
	0x2f00,						// move.l d0,-(sp)
	0xa9b5,						// _SystemMenu
	0x205f,						// movea.l (sp)+,a0
	0x588f,						// addq.l #4,sp         startPt
	0x4297,						// clr.l (sp)
	0x4ed0						// jmp (a0)
};

// a2 = 16 bytes for the serial numbers of the running and the front process
static const uint16 front_code[] = {
	0x558f,						// subq.l #2,sp         OSErr result
	0x4852,						// pea (a2)
	0x3f3c, 0x0037,				// move.w #$37,-(sp)    GetCurrentProcess
	0xa88f,						// _OSDispatch
	0x558f,						// subq.l #2,sp
	0x486a, 0x0008,				// pea 8(a2)
	0x70ff,						// moveq #-1,d0
	0x2f00,						// move.l d0,-(sp)
	0x3f3c, 0x0039,				// move.w #$39,-(sp)    GetFrontProcess
	0xa88f,						// _OSDispatch
	0x588f,						// addq.l #4,sp
	0x4e75						// rts
};

// a2 = window; returns d0 = GetWVariant()
static const uint16 window_variant_code[] = {
	0x558f,						// subq.l #2,sp
	0x2f0a,						// move.l a2,-(sp)
	0xa80a,						// _GetWVariant
	0x301f,						// move.w (sp)+,d0
	0x4e75						// rts
};

// Returns d0 = HMGetBalloons() in the high byte
static const uint16 get_balloons_code[] = {
	0x558f,						// subq.l #2,sp
	0x303c, 0x0003,				// move.w #3,d0         HMGetBalloons
	0xa830,						// _Pack14
	0x301f,						// move.w (sp)+,d0
	0x4e75						// rts
};

// Like system_menu_code, but show or hide the help balloons
static const uint16 toggle_balloons_code[] = {
	0x558f,						// subq.l #2,sp
	0x303c, 0x0003,				// move.w #3,d0         HMGetBalloons
	0xa830,						// _Pack14
	0x301f,						// move.w (sp)+,d0
	0x0240, 0x0100,				// andi.w #$100,d0
	0x0a40, 0x0100,				// eori.w #$100,d0
	0x558f,						// subq.l #2,sp         OSErr result
	0x3f00,						// move.w d0,-(sp)
	0x303c, 0x0104,				// move.w #$104,d0      HMSetBalloons
	0xa830,						// _Pack14
	0x548f,						// addq.l #2,sp
	0x205f,						// movea.l (sp)+,a0
	0x588f,						// addq.l #4,sp         startPt
	0x4297,						// clr.l (sp)
	0x4ed0						// jmp (a0)
};

uint32 SlotROMStickyProcs[STICKY_KINDS];
uint32 SlotROMMenuChosenProc = 0, SlotROMSystemMenuProc = 0, SlotROMFrontProc = 0, SlotROMWindowVariantProc = 0;
uint32 SlotROMGetBalloonsProc = 0, SlotROMToggleBalloonsProc = 0;
uint32 SlotROMTrackControl = 0, SlotROMGetMouse = 0, SlotROMTestControlProc = 0;	// Not in a slot ROM here
static const int FILTERS = 8;
static uint32 filter_procs[FILTERS];				// Entries of our filter
static uint32 resize_proc, new_desk_proc, copy_desk_proc, set_desk_proc, alert_volume_proc;

template <size_t N> static uint32 make_proc(const uint16 (&code)[N])
{
	const uint32 p = SheepMem::ReserveProc(sizeof(code));
	for (size_t i = 0; i < N; i++)
		WriteMacInt16(p + i * 2, code[i]);
	return p;
}

static volatile uint32 pending_id = 0;			// Resolution waiting to be switched to (0 = none)
static volatile int pending_depth = -1;			// -1 = keep
static volatile int pending_desktop = DESKTOP_KEEP;
static uint32 next_filters[FILTERS];			// The filters that were there before each entry of ours
static int entries = 0;							// Entries used so far
static int entry = 0;							// The one that does the work: the last that was put first
static bool installed = false;
static int quiet_ticks = 0;						// Ticks since our filter last ran
static int calls = 0;							// Filter calls since the last tick
static bool busy = false;
static uint32 key_pattern = 0;					// What DeskCPat holds while our pattern is in use
static uint32 normal_pattern = 0;				// Copy of the old Mac's own desktop pattern meanwhile
static bool alert_volume_set = false;

void VideoRequestResolution(uint32 resolution_id)
{
	pending_depth = -1;
	pending_id = resolution_id;
}

void VideoRequestMode(uint32 resolution_id, int depth, int desktop)
{
	pending_depth = depth;
	pending_desktop = desktop;
	pending_id = resolution_id;
}

void VideoGuestReset(void)
{
	pending_id = 0;
	pending_desktop = DESKTOP_KEEP;
	installed = false;
	key_pattern = normal_pattern = 0;
	alert_volume_set = false;
	busy = false;				// It may have crashed while we used it
	ScrollReset();
	AppearanceThemeReset();
	StickyMenusReset();
	HostMenusReset();
	if (filter_procs[0] == 0) {
		SlotROMTrackControl = make_proc(track_control_code);
		SlotROMGetMouse = make_proc(get_mouse_code);
		SlotROMTestControlProc = make_proc(test_control_code);
		SlotROMStickyProcs[STICKY_MENU_BAR] = make_proc(menu_select_code);
		SlotROMStickyProcs[STICKY_POPUP] = make_proc(popup_select_code);
		SlotROMMenuChosenProc = make_proc(menu_chosen_code);
		SlotROMSystemMenuProc = make_proc(system_menu_code);
		SlotROMFrontProc = make_proc(front_code);
		SlotROMWindowVariantProc = make_proc(window_variant_code);
		SlotROMGetBalloonsProc = make_proc(get_balloons_code);
		SlotROMToggleBalloonsProc = make_proc(toggle_balloons_code);
		resize_proc = make_proc(resize_code);
		new_desk_proc = make_proc(new_desk_code);
		copy_desk_proc = make_proc(copy_desk_code);
		set_desk_proc = make_proc(set_desk_code);
		alert_volume_proc = make_proc(alert_volume_code);
		for (int i = 0; i < FILTERS; i++) {
			filter_code[1] = i;
			filter_procs[i] = make_proc(filter_code);
		}
	}
}

static bool program_running(void)
{
	const uint8 name_length = ReadMacInt8(0x910);		// CurApName
	return name_length > 0 && name_length < 32;
}

static bool alert_volume_pending(void)
{
	return !alert_volume_set && program_running() && ReadMacInt16(0x15a) >= 0x0750;
}

// The menus need our filter all the time
static bool menus_pending(void)
{
	return program_running() && (StickyMenusNeeded() || HostMenusWanted());
}

static void set_alert_volume(M68kRegisters *r)
{
	alert_volume_set = true;
	const int percent = PrefsFindInt32("alertvolume");
	if (percent < 0 || percent >= 100 || PrefsFindBool("nosound"))
		return;
	M68kRegisters q = *r;
	const uint32 volume = 0x0100 * percent / 100;
	q.d[3] = volume << 16 | volume;
	Execute68k(alert_volume_proc, &q);
	D(bug("alert volume %08x -> %08x, error %d\n", q.d[2], q.d[3], (int16)q.d[0]));
}

static void change_desktop(M68kRegisters *r, int desktop)
{
	uint32 pattern = 0;
	M68kRegisters q = *r;
	if (desktop == DESKTOP_KEY_COLOR) {
		if (normal_pattern && ReadMacInt32(DeskCPat) == key_pattern)
			return;		// Still in place
		q.a[0] = ReadMacInt32(DeskCPat);
		if (q.a[0] == 0)
			return;
		Execute68k(copy_desk_proc, &q);
		normal_pattern = q.d[0];
		q = *r;
		Execute68k(new_desk_proc, &q);
		pattern = q.d[0];
	} else if (desktop == DESKTOP_NORMAL) {
		pattern = normal_pattern;
		normal_pattern = 0;
	}
	if (pattern) {
		q = *r;
		q.a[0] = pattern;
		Execute68k(set_desk_proc, &q);
		if (desktop == DESKTOP_KEY_COLOR)
			key_pattern = ReadMacInt32(DeskCPat);
	}
}

// Called 60 times a second: put our filter in place when there's a change to make
void VideoResizeTick(void)
{
	calls = 0;
	ScrollTick();
	AppearanceThemeTick();
	if (filter_procs[0] == 0)
		return;
	const bool now = pending_id != 0 || pending_desktop != DESKTOP_KEEP || alert_volume_pending() || ScrollPending() || DiskEjectPending() || AppearanceThemePending();
	if (!now && !menus_pending())
		return;
	if (installed && ++quiet_ticks < 120)
		return;
	quiet_ticks = 0;
	const uint32 current = ReadMacInt32(jGNEFilter);
	if (!installed)
		entries = 0;
	for (int i = 0; i < entries; i++)
		if (current == filter_procs[i]) {
			entry = i;
			return;
		}
	// Another filter came before ours. It may well call ours later, when a program asks for
	// events again, so ours goes in with another entry: with the same one, the two would call
	// each other for ever.
	if (entries == FILTERS)
		return;
	if (installed && !now && current != next_filters[entry])
		return;		// Another filter went in front of ours; it calls ours when the program isn't busy
	entry = entries++;
	next_filters[entry] = current;
	WriteMacInt32(jGNEFilter, filter_procs[entry]);
	installed = true;
}

void VideoGNEFilter(M68kRegisters *r)
{
	const uint32 called = ReadMacInt32(r->a[7]);
	if (called >= FILTERS) {
		WriteMacInt32(r->a[7], 0);
		return;
	}
	// Safety: if the filter chain ever loops back to us, stop passing calls on
	if (++calls > 10000)
		next_filters[called] = 0;
	WriteMacInt32(r->a[7], next_filters[called]);
	if ((int)called != entry)
		return;
	quiet_ticks = 0;
	if (busy)
		return;
	busy = true;

	if (alert_volume_pending())
		set_alert_volume(r);
	ScrollGNEFilter(r);
	HostMenusGNEFilter(r);
	StickyMenusGNEFilter(r);
	DiskEjectFilter();
	AppearanceThemeFilter();

	// Change the desktop first: switching the size then redraws everything
	const int desktop = pending_desktop;
	if (desktop != DESKTOP_KEEP) {
		pending_desktop = DESKTOP_KEEP;
		change_desktop(r, desktop);
	}

	const uint32 id = pending_id, gdh = ReadMacInt32(MainDevice);
	pending_id = 0;
	const VideoInfo &now = VModes[cur_mode];
	const uint32 depth = pending_depth < 0 ? now.viAppleMode : pending_depth;
	if (id != 0 && gdh != 0 && (id != now.viAppleID || depth != now.viAppleMode)) {
		M68kRegisters q = *r;	// Keep the running program's registers (A5 above all)
		q.a[0] = gdh;
		q.d[1] = id;
		q.d[2] = depth;
		Execute68k(resize_proc, &q);
		if ((int16)q.d[0] != 0)
			printf("Beige Box: could not change the screen size (Display Manager error %d)\n", (int16)q.d[0]);
	}
	busy = false;
}
