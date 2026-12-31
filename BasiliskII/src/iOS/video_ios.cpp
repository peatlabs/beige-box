/*
 *  video_ios.cpp - Screen and input for iPadOS
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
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
#include "tablet.h"
#include "host_menus.h"
#include "macos_util.h"
#include <atomic>
#include <mutex>
#include <string>
#include "prefs.h"
#include "user_strings.h"
#include "video.h"
#include "scroll_wheel.h"
#include "sticky_menus.h"
#include "ios_core.h"
#include "saved_state.h"

#define DEBUG 0
#include "debug.h"

/*
 *  The old Mac draws into CoreFrameBuffer. The app calls CoreScreen() for each frame it
 *  shows, which converts the rows that have changed.
 */

static pthread_mutex_t screen_lock = PTHREAD_MUTEX_INITIALIZER;
static video_mode mode;						// These are guarded by screen_lock
static bool mode_valid = false;
static bool redraw_all = false;
static uint32_t colors[256];
static std::vector<uint8> shown;			// What was converted last
static std::vector<uint32_t> pixels;

class IOS_monitor_desc : public monitor_desc {
public:
	IOS_monitor_desc(const vector<video_mode> &available, video_depth depth, uint32 id) : monitor_desc(available, depth, id) {}
	virtual void switch_to_current_mode(void);
	virtual void set_palette(uint8 *pal, int num);
	virtual void set_gamma(uint8 *, int) {}
};

void IOS_monitor_desc::switch_to_current_mode(void)
{
	pthread_mutex_lock(&screen_lock);
	mode = get_current_mode();
	const size_t size = mode.bytes_per_row * mode.y;
	memset(CoreFrameBuffer, 0, size);
	shown.assign(size, 0);
	pixels.assign(mode.x * mode.y, 0);
	for (int i = 0; i < 256; i++)
		colors[i] = i & 1 ? 0 : 0xffffff;
	redraw_all = mode_valid = true;
	pthread_mutex_unlock(&screen_lock);
	set_mac_frame_base(Host2MacAddr(CoreFrameBuffer));
}

void IOS_monitor_desc::set_palette(uint8 *pal, int num)
{
	if (num <= 0)
		return;
	pthread_mutex_lock(&screen_lock);
	for (int i = 0; i < 256; i++) {
		const uint8 *c = pal + i % num * 3;
		const uint32_t color = c[0] << 16 | c[1] << 8 | c[2];
		redraw_all |= colors[i] != color;
		colors[i] = color;
	}
	pthread_mutex_unlock(&screen_lock);
}

static void convert_row(const uint8 *src, uint32_t *dst, int width)
{
	switch (mode.depth) {
		case VDEPTH_1BIT:
			for (int x = 0; x < width; x++)
				dst[x] = colors[src[x >> 3] >> (7 - (x & 7)) & 1];
			break;
		case VDEPTH_2BIT:
			for (int x = 0; x < width; x++)
				dst[x] = colors[src[x >> 2] >> (6 - (x & 3) * 2) & 3];
			break;
		case VDEPTH_4BIT:
			for (int x = 0; x < width; x++)
				dst[x] = colors[src[x >> 1] >> (x & 1 ? 0 : 4) & 15];
			break;
		case VDEPTH_8BIT:
			for (int x = 0; x < width; x++)
				dst[x] = colors[src[x]];
			break;
		case VDEPTH_16BIT:
			for (int x = 0; x < width; x++) {
				const uint32_t c = src[x * 2] << 8 | src[x * 2 + 1];
				const uint32_t r = c >> 10 & 31, g = c >> 5 & 31, b = c & 31;
				dst[x] = (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
			}
			break;
		case VDEPTH_32BIT:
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
		const uint32 row = mode.bytes_per_row;
		for (uint32 y = 0; y < mode.y; y++) {
			const uint8 *now = CoreFrameBuffer + y * row;
			uint8 *before = &shown[y * row];
			if (!redraw_all && memcmp(now, before, row) == 0)
				continue;
			memcpy(before, now, row);		// The old Mac may be drawing: convert what we keep
			convert_row(before, &pixels[y * mode.x], mode.x);
			changed = true;
		}
		redraw_all = false;
		out = pixels.data();
		width = mode.x;
		height = mode.y;
	}
	pthread_mutex_unlock(&screen_lock);
	return changed;
}

uint32_t CorePixel(int x, int y)
{
	pthread_mutex_lock(&screen_lock);
	const uint32_t c = mode_valid && x >= 0 && y >= 0 && x < (int)mode.x && y < (int)mode.y ? pixels[y * mode.x + x] : 0;
	pthread_mutex_unlock(&screen_lock);
	return c;
}


/*
 *  Initialization
 */

static vector<video_mode> modes;

static void add_modes(int width, int height, uint32 id)
{
	for (const video_mode &m : modes)
		if ((int)m.x == width && (int)m.y == height)
			return;
	for (int d = VDEPTH_1BIT; d <= VDEPTH_32BIT; d++) {
		video_mode m;
		m.x = width;
		m.y = height;
		m.resolution_id = id;
		m.depth = (video_depth)d;
		m.bytes_per_row = (TrivialBytesPerRow(width, m.depth) + 3) & ~3;
		m.user_data = 0;
		if (m.bytes_per_row * m.y <= CORE_FRAME_BUFFER_SIZE)
			modes.push_back(m);
	}
}

bool VideoInit(bool classic)
{
	int width = 1024, height = 768;
	const char *screen = PrefsFindString("screen");
	if (screen)
		sscanf(screen, "win/%d/%d", &width, &height);
	width = std::min(std::max(width, 512), 2048);
	height = std::min(std::max(height, 342), 2048);

	video_depth depth = VDEPTH_8BIT;
	if (classic) {
		video_mode m = {512, 342, 0x80, VDEPTH_1BIT, 64, 0};
		modes.push_back(m);
		depth = VDEPTH_1BIT;
	} else {
		// The Monitors control panel offers these. The IDs are those of Beige Box for the Mac
		add_modes(width, height, 0x80);
		add_modes(512, 384, 0x81);
		add_modes(640, 480, 0x82);
		add_modes(800, 600, 0x83);
		add_modes(832, 624, 0x84);
		add_modes(1024, 768, 0x85);
		add_modes(1152, 870, 0x86);
		add_modes(1280, 960, 0x87);
		const int bits = PrefsFindInt32("displaycolordepth");
		if (bits)
			depth = DepthModeForPixelDepth(bits);
	}
	IOS_monitor_desc *monitor = new IOS_monitor_desc(modes, depth, 0x80);
	VideoMonitors.push_back(monitor);
	monitor->switch_to_current_mode();
	ADBSetRelMouseMode(false);
	return true;
}

void VideoExit(void) {}
void VideoQuitFullScreen(void) {}
void VideoRefresh(void) {}

/*
 *  Commands to zoom in and out in the menus of the program in front: two items in the same menu,
 *  with the keys + (or =) and -, and a name that sounds like it. In other programs, those keys
 *  may do anything
 */

static std::atomic<int> zoom_in_key(0), zoom_out_key(0);	// Key codes, 0 = none
static std::atomic<bool> photoshop(false);				// It's in front

static bool sounds_like_zoom(const std::string &text)
{
	std::string s;
	for (char c : text)
		s += c >= 'A' && c <= 'Z' ? c + 32 : c;
	for (const char *word : {"zoom", "magnif", "enlarge", "reduce", "larger", "smaller"})
		if (s.find(word) != std::string::npos)
			return true;
	return false;
}

static void look_for_zoom(void)
{
	static int seen = -1;
	if (!HasMacStarted())
		return;
	HostMenusSet(true);				// Reads the menus. It's off after a restart
	HostMenusTick();
	if (seen == HostMenusChanges())
		return;
	seen = HostMenusChanges();
	int in = 0, out = 0;
	bool ps = false;
	for (const host_menu &top : HostMenus()) {
		if (top.title.find("Photoshop") != std::string::npos)	// The list of programs has the name of the one in front
			ps = true;
		std::vector<const host_menu *> list = {&top};
		for (const host_menu_item &t : top.items)
			if (t.submenu)
				if (const host_menu *sub = HostMenuWithID(t.submenu))
					list.push_back(sub);
		for (const host_menu *m : list) {
			int i = 0, o = 0;
			for (const host_menu_item &t : m->items) {
				if (!sounds_like_zoom(t.text))
					continue;
				if (t.key == '+' || t.key == '=')
					i = t.key == '+' ? 0x45 : 0x51;	// On the keypad, they are the same in all languages
				else if (t.key == '-')
					o = 0x4e;
			}
			if (i && o && !in) {
				in = i;
				out = o;
			}
		}
	}
	zoom_in_key = in;
	zoom_out_key = out;
	photoshop = ps;
}

bool CoreCanZoom(void)
{
	return zoom_in_key != 0;
}

void CoreZoom(bool in)
{
	const int key = in ? zoom_in_key : zoom_out_key, command = 0x37, option = 0x3a;
	CoreUse use;
	if (key == 0 || !use.ok)
		return;
	const bool hold_option = photoshop;		// Its zoom keys also resize the window, unless Option is held
	ADBKeyDown(command);
	if (hold_option)
		ADBKeyDown(option);
	ADBKeyDown(key);
	ADBKeyUp(key);
	if (hold_option)
		ADBKeyUp(option);
	ADBKeyUp(command);
}

/*
 *  Photoshop's hand tool: is a place in a picture? Anywhere else, such as on a palette, holding the
 *  mouse button would do something. The windows of pictures have the magnification in their titles
 */

struct mac_rect {
	int top, left, bottom, right;
	bool has(int x, int y) const {return y >= top && y < bottom && x >= left && x < right;}
};
struct photoshop_window {
	mac_rect all, inside;
	bool picture;
};
static std::vector<photoshop_window> photoshop_windows;		// From front to back
static std::mutex photoshop_lock;

static uint32 pointer_at(uint32 addr)
{
	const uint32 p = ReadMacInt32(addr);
	return p && !(p & 1) && p < RAMBaseMac + RAMSize - 256 ? p : 0;
}

static mac_rect region_box(uint32 addr)			// Of a handle to a region there
{
	const uint32 handle = pointer_at(addr), r = handle ? pointer_at(handle) : 0;
	if (r == 0)
		return {0, 0, 0, 0};
	return {(int16)ReadMacInt16(r + 2), (int16)ReadMacInt16(r + 4), (int16)ReadMacInt16(r + 6), (int16)ReadMacInt16(r + 8)};
}

static void look_for_pictures(void)
{
	const uint32 CurApName = 0x910, WindowList = 0x9d6;
	if (!photoshop)
		return;
	std::string name;
	for (int i = 1, n = ReadMacInt8(CurApName); i <= n && i < 32; i++)
		name += (char)ReadMacInt8(CurApName + i);
	if (name.find("Photoshop") == std::string::npos)
		return;						// Another program has its turn, and this would be its list
	std::vector<photoshop_window> list;
	uint32 w = pointer_at(WindowList);
	for (int n = 0; w && n < 200; w = pointer_at(w + 144), n++) {
		if (!ReadMacInt8(w + 110))	// Not visible
			continue;
		photoshop_window p = {region_box(w + 114), region_box(w + 118), false};
		const uint32 handle = pointer_at(w + 134), title = handle ? pointer_at(handle) : 0;
		for (int i = 1, l = title ? ReadMacInt8(title) : 0; i <= l; i++)
			if (ReadMacInt8(title + i) == '%')
				p.picture = true;
		p.inside.bottom -= 15;		// Scroll bars
		p.inside.right -= 15;
		list.push_back(p);
	}
	std::lock_guard<std::mutex> lock(photoshop_lock);
	photoshop_windows.swap(list);
}

bool CoreCanDragPicture(int x, int y)
{
	if (!photoshop)
		return false;
	std::lock_guard<std::mutex> lock(photoshop_lock);
	for (const photoshop_window &w : photoshop_windows)
		if (w.all.has(x, y))
			return w.picture && w.inside.has(x, y);
	return false;
}

void VideoInterrupt(void)			// 60 times a second
{
	ArrowTick();
	look_for_zoom();
	look_for_pictures();
	StickyMenusSet(true);			// Menus stay open after a click, which suits a finger, too
	StickyMenusTick();
	VideoResizeTick();
}


void VideoDeviceState(SavedState &s)
{
	pthread_mutex_lock(&screen_lock);
	s.value(colors);
	s.bytes(CoreFrameBuffer, mode.bytes_per_row * mode.y);
	redraw_all = true;
	pthread_mutex_unlock(&screen_lock);
}

// Of the old Mac that has ended
void VideoFree(void)
{
	std::vector<uint8>().swap(shown);
	std::vector<uint32_t>().swap(pixels);
}


/*
 *  Input. All of this comes from the app's main thread, also when there's no old Mac
 */

void CorePointerMoved(int x, int y)
{
	CoreUse use;
	if (!use.ok)
		return;
	if (!StickyMenusMouseMoved(x, y))
		ADBMouseMoved(x, y);
}

void CoreButton(int button, bool down)
{
	CoreUse use;
	if (!use.ok)
		return;
	if (button == 0)
		down ? StickyMenusMouseDown() : StickyMenusMouseUp();
	else
		down ? ADBMouseDown(button) : ADBMouseUp(button);
}

void CorePressure(float pressure)
{
	TabletPressure(pressure);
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
	if (!use.ok)
		return;
	down ? ADBKeyDown(code) : ADBKeyUp(code);
}

bool CoreCancelMenu(void)
{
	CoreUse use;
	return use.ok && StickyMenusCancel();
}
