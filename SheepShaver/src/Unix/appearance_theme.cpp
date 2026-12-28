/*
 *  appearance_theme.cpp - Beige Box: puts our theme in Mac OS 8.5 to 9
 *
 *  Basilisk II draws the OS X look itself, in place of System 7's 68K code. In Mac OS 8.5
 *  and later that code is in PowerPC libraries, but the Appearance Manager can draw
 *  everything with a theme: a file in System Folder:Appearance:Theme Files, which the
 *  Appearance control panel lists. Ours is made by BeigeBox/Theme/make_appearance.py.
 *  The old Mac writes the file itself, when a program asks for an event.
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
#include "macos_util.h"
#include "thunks.h"
#include "appearance_theme.h"

#include <pthread.h>

#define DEBUG 0
#include "debug.h"

static const char THEME_NAME[] = "Beige Box";
static const char OUR_MARK[] = "part of Beige Box";		// In the version of all our themes
static const uint32 THEME_TYPE = FOURCC('t','h','m','e'), THEME_CREATOR = FOURCC('t','t','h','m');
static const int TIMEOUT = 10 * 60;						// Ticks

// Fields of parameter blocks
enum {
	pbNamePtr = 18, pbVRefNum = 22, pbRefNum = 24, pbPermission = 27, pbDirIndex = 28, pbFinderInfo = 32,
	pbBuffer = 32, pbReqCount = 36, pbActCount = 40, pbPosMode = 44, pbDirID = 48, pbResourceSize = 64,
	pbSize = 122
};
static const uint32 BLOCK_SIZE = 0x8000;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static std::string waiting;								// The theme to add
static void (*callback)(int) = NULL;
static volatile int ticks_left = 0;						// 0 = nothing to do

// a0 = address for vRefNum, a1 = address for dirID; returns d0 = OSErr
static const uint16 find_folder_code[] = {
	0x558f,						// subq.l #2,sp         OSErr result
	0x3f3c, 0x8000,				// move.w #kOnSystemDisk,-(sp)
	0x2f3c, 0x7468, 0x6d65,		// move.l #'thme',-(sp)
	0x4227,						// clr.b -(sp)          don't create it
	0x2f08,						// move.l a0,-(sp)
	0x2f09,						// move.l a1,-(sp)
	0x7000,						// moveq #0,d0          FindFolder
	0xa823,						// _AliasDispatch
	0x301f,						// move.w (sp)+,d0
	0x4e75						// rts
};
static uint32 find_folder_proc = 0;

void AppearanceThemeInstall(const std::string &resource_fork, void (*done)(int))
{
	pthread_mutex_lock(&lock);
	waiting = resource_fork;
	callback = done;
	ticks_left = TIMEOUT;
	pthread_mutex_unlock(&lock);
}

bool AppearanceThemePending(void)
{
	return ticks_left > 0;
}

static void finish(int result)
{
	pthread_mutex_lock(&lock);
	void (*done)(int) = callback;
	callback = NULL;
	ticks_left = 0;
	waiting.clear();
	pthread_mutex_unlock(&lock);
	if (done)
		done(result);
}

void AppearanceThemeReset(void)
{
	if (find_folder_proc == 0) {
		find_folder_proc = SheepMem::ReserveProc(sizeof(find_folder_code));
		for (size_t i = 0; i < sizeof(find_folder_code) / 2; i++)
			WriteMacInt16(find_folder_proc + i * 2, find_folder_code[i]);
	}
}

void AppearanceThemeTick(void)
{
	if (ticks_left > 0 && --ticks_left == 0)
		finish(THEME_NO_ANSWER);
}

static uint32 new_block(uint32 size)
{
	M68kRegisters r;
	memset(&r, 0, sizeof(r));
	r.d[0] = size;
	Execute68kTrap(0xa71e, &r);			// NewPtrSysClear()
	return r.a[0];
}

static void free_block(uint32 p)
{
	if (p == 0)
		return;
	M68kRegisters r;
	memset(&r, 0, sizeof(r));
	r.a[0] = p;
	Execute68kTrap(0xa01f, &r);			// DisposePtr()
}

namespace {

// The theme's file
class ThemeFile {
public:
	ThemeFile() : pb(new_block(pbSize + 64)), buffer(new_block(BLOCK_SIZE)), vref(0), dir(0) {}
	~ThemeFile() { free_block(buffer); free_block(pb); }

	int install(const std::string &theme);

private:
	uint32 pb, buffer;					// The name comes after the parameter block
	int16 vref;
	uint32 dir;

	int call(uint16 trap)
	{
		M68kRegisters r;
		memset(&r, 0, sizeof(r));
		r.a[0] = pb;
		Execute68kTrap(trap, &r);
		return (int16)r.d[0];
	}

	int file_call(uint16 trap)			// One that takes a name and folder
	{
		WriteMacInt32(pb + pbNamePtr, pb + pbSize);
		WriteMacInt16(pb + pbVRefNum, vref);
		WriteMacInt16(pb + pbDirIndex, 0);
		WriteMacInt32(pb + pbDirID, dir);
		return call(trap);
	}

	int find_folder()
	{
		M68kRegisters r;
		memset(&r, 0, sizeof(r));
		r.a[0] = buffer;
		r.a[1] = buffer + 4;
		Execute68k(find_folder_proc, &r);
		vref = ReadMacInt16(buffer);
		dir = ReadMacInt32(buffer + 4);
		return (int16)r.d[0];
	}

	int open(uint8 permission)
	{
		WriteMacInt32(pb + pbDirIndex, 0);		// ioMisc here
		WriteMacInt8(pb + pbPermission, permission);
		return file_call(0xa20a);		// PBHOpenRF()
	}

	int transfer(uint16 trap, uint32 size)
	{
		WriteMacInt32(pb + pbBuffer, buffer);
		WriteMacInt32(pb + pbReqCount, size);
		WriteMacInt32(pb + pbPosMode, 0);		// From where it is
		WriteMacInt16(pb + pbPosMode + 4, 0);
		return call(trap);
	}

	int read(uint32 size, std::string &out);
	int write(const std::string &theme);
};

int ThemeFile::read(uint32 size, std::string &out)
{
	int error = open(1);				// fsRdPerm
	if (error)
		return error;
	while (error == noErr && out.size() < size) {
		const uint32 n = std::min(BLOCK_SIZE, uint32(size - out.size()));
		error = transfer(0xa002, n);	// PBRead()
		if (error == noErr)
			out.append((const char *)Mac2HostAddr(buffer), n);
	}
	call(0xa001);						// PBClose()
	return error;
}

int ThemeFile::write(const std::string &theme)
{
	int error = file_call(0xa208);		// PBHCreate()
	if (error)
		return error;
	error = open(3);					// fsRdWrPerm
	if (error == noErr) {
		for (size_t at = 0; error == noErr && at < theme.size(); at += BLOCK_SIZE) {
			const uint32 n = std::min(size_t(BLOCK_SIZE), theme.size() - at);
			Host2Mac_memcpy(buffer, theme.data() + at, n);
			error = transfer(0xa003, n);	// PBWrite()
		}
		const int close_error = call(0xa001);
		if (error == noErr)
			error = close_error;
	}
	// It's a theme only once it's complete
	if (error == noErr)
		error = file_call(0xa20c);		// PBHGetFInfo()
	if (error == noErr) {
		WriteMacInt32(pb + pbFinderInfo, THEME_TYPE);
		WriteMacInt32(pb + pbFinderInfo + 4, THEME_CREATOR);
		error = file_call(0xa20d);		// PBHSetFInfo()
	}
	if (error)
		file_call(0xa209);				// PBHDelete()
	WriteMacInt32(pb + pbNamePtr, 0);
	WriteMacInt16(pb + pbVRefNum, vref);
	call(0xa013);						// PBFlushVol()
	return error;
}

int ThemeFile::install(const std::string &theme)
{
	if (pb == 0 || buffer == 0)
		return memFullErr;
	WriteMacInt8(pb + pbSize, strlen(THEME_NAME));
	Host2Mac_memcpy(pb + pbSize + 1, THEME_NAME, strlen(THEME_NAME));

	int error = find_folder();
	if (error)
		return error;
	error = file_call(0xa20c);			// PBHGetFInfo()
	if (error == noErr) {
		std::string there;
		const uint32 size = ReadMacInt32(pb + pbResourceSize);
		if (ReadMacInt32(pb + pbFinderInfo) != THEME_TYPE || size > 0x400000)
			return THEME_NAME_TAKEN;
		error = read(size, there);
		if (error)
			return error;
		if (there == theme)
			return THEME_THERE;
		if (there.find(OUR_MARK) == std::string::npos)
			return THEME_NAME_TAKEN;
		error = file_call(0xa209);		// PBHDelete(): an older one of ours
		if (error)
			return error;
	} else if (error != fnfErr)
		return error;
	return write(theme);
}

}	// namespace

void AppearanceThemeFilter(void)
{
	if (!AppearanceThemePending() || find_folder_proc == 0)
		return;
	if (ReadMacInt16(0x15a) < 0x0850) {		// SysVersion
		finish(THEME_OLD_SYSTEM);
		return;
	}
	pthread_mutex_lock(&lock);
	const std::string theme = waiting;
	pthread_mutex_unlock(&lock);
	int result;
	{
		ThemeFile file;
		result = file.install(theme);
	}
	D(bug("theme: %d\n", result));
	finish(result);
}
