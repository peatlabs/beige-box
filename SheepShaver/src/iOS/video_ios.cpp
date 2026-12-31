/*
 *  video_ios.cpp - Screen and input of the PowerPC emulator for iPadOS
 *
 *  Beige Box (C) 2026, based on SheepShaver (C) 1997-2008 Christian Bauer and Marc Hellwig
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include "sysdeps.h"

#include <algorithm>
#include <vector>

#include "cpu_emulation.h"
#include "main.h"
#include "adb.h"
#include "macos_util.h"
#include "prefs.h"
#include "scroll_wheel.h"
#include "tablet.h"
#include "video.h"
#include "video_defs.h"
#include "ios_core.h"
#include "saved_state.h"

#define DEBUG 0
#include "debug.h"

static pthread_mutex_t screen_lock = PTHREAD_MUTEX_INITIALIZER;
static bool mode_valid = false, redraw_all = false;		// These are guarded by screen_lock
static VideoInfo mode;
static uint32_t colors[256];
static std::vector<uint8> shown;
static std::vector<uint32_t> pixels;

static void open_screen(void)
{
	pthread_mutex_lock(&screen_lock);
	mode = VModes[cur_mode];
	const size_t size = mode.viRowBytes * mode.viYsize;
	memset(CoreFrameBuffer, 0, size);
	shown.assign(size, 0);
	pixels.assign(mode.viXsize * mode.viYsize, 0);
	redraw_all = mode_valid = true;
	pthread_mutex_unlock(&screen_lock);
	screen_base = Host2MacAddr(CoreFrameBuffer);
}

static void convert_row(const uint8 *src, uint32_t *dst, int width)
{
	switch (mode.viAppleMode) {
		case APPLE_1_BIT:
			for (int x = 0; x < width; x++)
				dst[x] = colors[src[x >> 3] >> (7 - (x & 7)) & 1];
			break;
		case APPLE_2_BIT:
			for (int x = 0; x < width; x++)
				dst[x] = colors[src[x >> 2] >> (6 - (x & 3) * 2) & 3];
			break;
		case APPLE_4_BIT:
			for (int x = 0; x < width; x++)
				dst[x] = colors[src[x >> 1] >> (x & 1 ? 0 : 4) & 15];
			break;
		case APPLE_8_BIT:
			for (int x = 0; x < width; x++)
				dst[x] = colors[src[x]];
			break;
		case APPLE_16_BIT:
			for (int x = 0; x < width; x++) {
				const uint32_t c = src[x * 2] << 8 | src[x * 2 + 1];
				const uint32_t r = c >> 10 & 31, g = c >> 5 & 31, b = c & 31;
				dst[x] = (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
			}
			break;
		case APPLE_32_BIT:
			for (int x = 0; x < width; x++)
				dst[x] = src[x * 4 + 1] << 16 | src[x * 4 + 2] << 8 | src[x * 4 + 3];
			break;
	}
}

bool CoreScreen(const uint32_t *&out, int &width, int &height)
{
	pthread_mutex_lock(&screen_lock);
	bool changed = false;
	if (mode_valid) {
		const uint32 row = mode.viRowBytes;
		for (uint32 y = 0; y < mode.viYsize; y++) {
			const uint8 *now = CoreFrameBuffer + y * row;
			uint8 *before = &shown[y * row];
			if (!redraw_all && memcmp(now, before, row) == 0)
				continue;
			memcpy(before, now, row);
			convert_row(before, &pixels[y * mode.viXsize], mode.viXsize);
			changed = true;
		}
		redraw_all = false;
		out = pixels.data();
		width = mode.viXsize;
		height = mode.viYsize;
	}
	pthread_mutex_unlock(&screen_lock);
	return changed;
}

uint32_t CorePixel(int x, int y)
{
	pthread_mutex_lock(&screen_lock);
	const uint32_t c = mode_valid && x >= 0 && y >= 0 && x < (int)mode.viXsize && y < (int)mode.viYsize ? pixels[y * mode.viXsize + x] : 0;
	pthread_mutex_unlock(&screen_lock);
	return c;
}


/*
 *  For video.cpp
 */

static void add_modes(int &n, int width, int height, uint32 id)
{
	for (int i = 0; i < n; i++)
		if (VModes[i].viXsize == width && VModes[i].viYsize == height)
			return;
	for (int d = APPLE_1_BIT; d <= APPLE_32_BIT; d++) {
		VideoInfo &m = VModes[n];
		m.viType = DIS_WINDOW;
		m.viXsize = width;
		m.viYsize = height;
		m.viAppleMode = d;
		m.viAppleID = id;
		m.viRowBytes = (TrivialBytesPerRow(width, d) + 15) & ~15;
		if (m.viRowBytes * height <= CORE_FRAME_BUFFER_SIZE)
			n++;
	}
}

bool VideoInit(void)
{
	int width = 1024, height = 768, n = 0;
	const char *screen = PrefsFindString("screen");
	if (screen)
		sscanf(screen, "win/%d/%d", &width, &height);
	width = std::min(std::max(width, 640), 2048) & ~7;
	height = std::min(std::max(height, 480), 2048);
	add_modes(n, width, height, BEIGEBOX_ID_MIN);
	add_modes(n, 640, 480, APPLE_640x480);
	add_modes(n, 800, 600, APPLE_800x600);
	add_modes(n, 832, 624, BEIGEBOX_ID_MIN + 1);
	add_modes(n, 1024, 768, APPLE_1024x768);
	add_modes(n, 1152, 870, BEIGEBOX_ID_MIN + 2);
	VModes[n].viType = DIS_INVALID;

	const int bits = PrefsFindInt32("displaycolordepth");
	const uint32 depth = DepthModeForPixelDepth(bits ? bits : 8);
	cur_mode = 0;
	for (int i = 0; i < n; i++)
		if (VModes[i].viAppleID == BEIGEBOX_ID_MIN && VModes[i].viAppleMode == depth)
			cur_mode = i;
	display_type = DIS_WINDOW;
	for (int i = 0; i < 256; i++)
		colors[i] = i & 1 ? 0 : 0xffffff;
	open_screen();
	private_data = NULL;
	video_activated = true;
	ADBSetRelMouseMode(false);
	return true;
}

void VideoExit(void) {}
void VideoQuitFullScreen(void) {}
void VideoRefresh(void) {}

// Of the old Mac that has ended
void VideoFree(void)
{
	std::vector<uint8>().swap(shown);
	std::vector<uint32_t>().swap(pixels);
}

// After VideoState(), which knows the mode and the colors
void VideoDeviceState(SavedState &s)
{
	if (s.loading) {
		open_screen();
		video_set_palette();
	}
	s.bytes(CoreFrameBuffer, VModes[cur_mode].viRowBytes * VModes[cur_mode].viYsize);
}

void VideoVBL(void)
{
	VideoResizeTick();
	ArrowTick();
	if (private_data != NULL && private_data->interruptsEnabled)
		VSLDoInterruptService(private_data->vslServiceID);
}

void video_set_palette(void)
{
	static const int sizes[] = {2, 4, 16, 256, 32, 256};
	pthread_mutex_lock(&screen_lock);
	const int n = sizes[VModes[cur_mode].viAppleMode - APPLE_1_BIT];
	for (int i = 0; i < 256; i++) {
		const rgb_color &c = mac_pal[i % n];
		const uint32_t color = c.red << 16 | c.green << 8 | c.blue;
		redraw_all |= colors[i] != color;
		colors[i] = color;
	}
	pthread_mutex_unlock(&screen_lock);
}

void video_set_gamma(int) {}
void video_set_cursor(void) {}
bool video_can_change_cursor(void) { return false; }
void video_set_dirty_area(int, int, int, int) {}

int16 video_mode_change(VidLocals *csSave, uint32 ParamPtr)
{
	const uint32 id = ReadMacInt32(ParamPtr + csData), depth = ReadMacInt16(ParamPtr + csMode);
	if (csSave->saveData == id && csSave->saveMode == depth)
		return noErr;
	for (int i = 0; VModes[i].viType != DIS_INVALID; i++) {
		if (VModes[i].viAppleMode != depth || VModes[i].viAppleID != id)
			continue;
		DisableInterrupt();
		cur_mode = i;
		open_screen();
		WriteMacInt32(ParamPtr + csBaseAddr, screen_base);
		csSave->saveBaseAddr = screen_base;
		csSave->saveData = id;
		csSave->saveMode = depth;
		csSave->savePage = ReadMacInt16(ParamPtr + csPage);
		EnableInterrupt();
		return noErr;
	}
	return paramErr;
}


/*
 *  Input, from the app's main thread
 */

void CorePointerMoved(int x, int y)
{
	CoreUse use;
	if (use.ok)
		ADBMouseMoved(x, y);
}

void CoreButton(int button, bool down)
{
	CoreUse use;
	if (use.ok)
		down ? ADBMouseDown(button) : ADBMouseUp(button);
}

void CoreScroll(int lines_down, int lines_right)
{
	CoreUse use;
	if (!use.ok)
		return;
	ScrollPointer(-1, -1);
	ScrollWheel(lines_down, lines_right);
}

void CoreKey(int code, bool down)
{
	CoreUse use;
	if (use.ok)
		down ? ADBKeyDown(code) : ADBKeyUp(code);
}


void CorePressure(float pressure)
{
	TabletPressure(pressure);
}

bool CoreCancelMenu(void) { return false; }
bool CoreCanZoom(void) { return false; }
void CoreZoom(bool) {}
bool CoreCanDragPicture(int, int) { return false; }
