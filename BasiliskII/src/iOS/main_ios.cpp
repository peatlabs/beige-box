/*
 *  main_ios.cpp - Startup, threads and interrupts for iPadOS
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#define BEIGEBOX_KEEPS_VARIABLES		// So those here are set again in CoreStart()
#include "sysdeps.h"

#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach-o/getsect.h>
#include <pthread/qos.h>
#include <sys/stat.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#include "cpu_emulation.h"
#include "sys.h"
#include "timer.h"
#include "xpram.h"
#include "video.h"
#include "prefs.h"
#include "rom_patches.h"
#include "main.h"
#include "macos_util.h"
#include "user_strings.h"
#include "version.h"
#include "sigsegv.h"
#include "m68k.h"
#include "newcpu.h"
#include "ios_core.h"
#include "saved_state.h"

#define DEBUG 0
#include "debug.h"

extern std::string UserPrefsPath;		// In prefs_unix.cpp

const uint32 ROM_MAX_SIZE = 0x100000;
const uint32 SCRATCH_MEM_SIZE = 0x10000;
const uint32_t CORE_FRAME_BUFFER_SIZE = 32 * 1024 * 1024;

// CPU and FPU type, addressing mode
int CPUType;
bool CPUIs68060;
int FPUType;
bool TwentyFourBitAddressing;

uint8 *ScratchMem = NULL;			// For the ROM to write to
char *vde_sock = NULL;
uint8_t *CoreFrameBuffer = NULL;

static pthread_t emul_thread, tick_thread, xpram_thread;
static bool tick_thread_active = false, xpram_thread_active = false;
static volatile bool threads_cancel = false;
static uint8 last_xpram[XPRAM_SIZE];
static std::string last_error;
static pthread_mutex_t xpram_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile bool running = false;
static pthread_mutex_t use_lock = PTHREAD_MUTEX_INITIALIZER;	// Guards running
static vm_address_t memory = 0;
static vm_size_t memory_size = 0;


/*
 *  The old Mac's memory: RAM, ROM, scratch memory and the screen, one after the other.
 *  The rest of its 4 GB is reserved, so that a program that uses a wild address can't
 *  reach the app's own memory. Those accesses fault, and sigsegv_handler() skips them.
 */

static bool allocate_memory(void)
{
	const vm_size_t used = (vm_size_t)RAMSize + ROM_MAX_SIZE + SCRATCH_MEM_SIZE + CORE_FRAME_BUFFER_SIZE;
	const vm_size_t whole = 0x100000000ULL + getpagesize();
	vm_address_t base = 0;
	memory_size = whole;
	if (vm_allocate(mach_task_self(), &base, whole, VM_FLAGS_ANYWHERE) == KERN_SUCCESS) {
		const vm_size_t start = (used + getpagesize() - 1) & -(vm_size_t)getpagesize();
		vm_protect(mach_task_self(), base + start, whole - start, FALSE, VM_PROT_NONE);
	} else if (vm_allocate(mach_task_self(), &base, used, VM_FLAGS_ANYWHERE) == KERN_SUCCESS)
		memory_size = used;
	else
		return false;
	memory = base;

	RAMBaseHost = (uint8 *)base;
	ROMBaseHost = RAMBaseHost + RAMSize;
	ScratchMem = ROMBaseHost + ROM_MAX_SIZE + SCRATCH_MEM_SIZE / 2;
	CoreFrameBuffer = ROMBaseHost + ROM_MAX_SIZE + SCRATCH_MEM_SIZE;
	MEMBaseDiff = (uintptr)RAMBaseHost;
	RAMBaseMac = 0;
	ROMBaseMac = Host2MacAddr(ROMBaseHost);
	return true;
}

static sigsegv_return_t sigsegv_handler(sigsegv_info_t *sip)
{
	// Only the old Mac's own mistakes: anything else is a bug in Beige Box
	const uintptr address = (uintptr)sigsegv_get_fault_address(sip);
	if (address - (uintptr)RAMBaseHost < 0x100000000ULL + 16)		// An access may cross the end
		return SIGSEGV_RETURN_SKIP_INSTRUCTION;
	return SIGSEGV_RETURN_FAILURE;
}


/*
 *  Threads
 */

void Set_pthread_attr(pthread_attr_t *attr, int priority)
{
	pthread_attr_init(attr);
	pthread_attr_set_qos_class_np(attr, priority > 0 ? QOS_CLASS_USER_INTERACTIVE : QOS_CLASS_USER_INITIATED, 0);
}

static void one_tick(void)
{
	static int tick_counter = 0;
	if (++tick_counter > 60) {
		tick_counter = 0;
		WriteMacInt32(0x20c, TimerDateTime());
		SetInterruptFlag(INTFLAG_1HZ);
		TriggerInterrupt();
	}
	if (ROMVersion != ROM_VERSION_CLASSIC || HasMacStarted()) {
		SetInterruptFlag(INTFLAG_60HZ);
		TriggerInterrupt();
	}
}

bool tick_inhibit;

static void *tick_func(void *)
{
	pthread_setname_np("Old Mac's 60 Hz");
	uint64 next = GetTicks_usec();
	while (!threads_cancel) {
		if (!tick_inhibit)
			one_tick();
		next += 16625;
		const int64 delay = next - GetTicks_usec();
		if (delay > 0)
			Delay_usec(delay);
		else if (delay < -16625)
			next = GetTicks_usec();
	}
	return NULL;
}

void CoreSavePRAM(void)
{
	pthread_mutex_lock(&xpram_lock);
	if (running && memcmp(last_xpram, XPRAM, XPRAM_SIZE)) {
		memcpy(last_xpram, XPRAM, XPRAM_SIZE);
		SaveXPRAM();
	}
	pthread_mutex_unlock(&xpram_lock);
}

static void *xpram_func(void *)
{
	while (!threads_cancel) {
		for (int i = 0; i < 600 && !threads_cancel; i++)
			Delay_usec(50000);
		CoreSavePRAM();
	}
	return NULL;
}


/*
 *  Mutexes and interrupt flags
 */

struct B2_mutex {
	pthread_mutex_t m;
};

B2_mutex *B2_create_mutex(void)
{
	B2_mutex *mutex = new B2_mutex;
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_INHERIT);		// For accurate timing
	pthread_mutex_init(&mutex->m, &attr);
	pthread_mutexattr_destroy(&attr);
	return mutex;
}

void B2_lock_mutex(B2_mutex *mutex)
{
	pthread_mutex_lock(&mutex->m);
}

void B2_unlock_mutex(B2_mutex *mutex)
{
	pthread_mutex_unlock(&mutex->m);
}

void B2_delete_mutex(B2_mutex *mutex)
{
	pthread_mutex_destroy(&mutex->m);
	delete mutex;
}

uint32 InterruptFlags = 0;

void SetInterruptFlag(uint32 flag)
{
	__atomic_fetch_or(&InterruptFlags, flag, __ATOMIC_SEQ_CST);
}

void ClearInterruptFlag(uint32 flag)
{
	__atomic_fetch_and(&InterruptFlags, ~flag, __ATOMIC_SEQ_CST);
}

void FlushCodeCache(void *, uint32)
{
}


uint16 emulated_ticks;

void cpu_do_check_ticks(void)			// Every 64K instructions
{
	static const int delay = PrefsFindInt32("delay");
	if (delay)
		usleep(delay);
}


/*
 *  Variables of the emulator (see config.h)
 */

static void reset_variables(void)
{
	static const char *const names[2] = {"__oldmac_data", "__oldmac_bss"};
	static uint8 *begin[2];
	static unsigned long size[2];
	static std::vector<uint8> original[2];
	Dl_info info;
	if (begin[0] == NULL && dladdr((void *)reset_variables, &info))
		for (int i = 0; i < 2; i++) {
			begin[i] = getsectiondata((const struct mach_header_64 *)info.dli_fbase, "__DATA", names[i], &size[i]);
			assert(begin[i]);
			original[i].assign(begin[i], begin[i] + size[i]);
		}
	else {
		VideoFree();
		for (int i = 0; i < 2; i++)
			memcpy(begin[i], original[i].data(), size[i]);
	}
}

CoreUse::CoreUse(void)
{
	pthread_mutex_lock(&use_lock);
	ok = running;
}

CoreUse::~CoreUse()
{
	pthread_mutex_unlock(&use_lock);
}


/*
 *  Sleep
 */

static const uint32 SLEEP_FILE = FOURCC('B','B','z','z');
static const uint32 SLEEP_VERSION = 1;		// To be changed with everything in saved_state.h

struct disk_stamp {
	std::string name;
	int64 size, seconds, nanoseconds;
};

enum {NOTHING, SLEEP, REMEMBER, TURN_OFF};
static std::atomic<int> request(NOTHING);
volatile bool SleepWanted = false;
static std::string sleep_path;
static bool wake = false;
static bool slept = false;
static uint64 rom_sum;						// Of the ROM with this version's patches
static dispatch_queue_t files(void)			// So that they are written and deleted in order
{
	static dispatch_queue_t queue = dispatch_queue_create("Sleep files", DISPATCH_QUEUE_SERIAL);
	return queue;
}
static dispatch_semaphore_t asleep = NULL;	// Somebody waits for the file

static uint64 sum(const uint8 *p, size_t size)
{
	uint64 s = 0xcbf29ce484222325ULL;
	for (size_t i = 0; i < size; i++)
		s = (s ^ p[i]) * 0x100000001b3ULL;
	return s;
}

static bool get_stamp(const std::string &path, disk_stamp &d)
{
	struct stat st;
	if (stat(path.c_str(), &st))
		return false;
	d.name = path.substr(path.rfind('/') + 1);
	d.size = st.st_size;
	d.seconds = st.st_mtimespec.tv_sec;
	d.nanoseconds = st.st_mtimespec.tv_nsec;
	return true;
}

// The file starts with the state of the disks: if anything else writes to them, what the
// old Mac remembers of them is wrong, and it would destroy them
static void disk_state(SavedState &s, std::vector<disk_stamp> &disks)
{
	s.same(SLEEP_FILE);
	s.same(SLEEP_VERSION);
	uint32 count = disks.size();
	s.value(count);
	if (s.loading) {
		disks.clear();
		if (count > 1000)
			s.ok = false;
	}
	for (uint32 i = 0; i < count && s.ok; i++) {
		disk_stamp d = {"", 0, 0, 0};
		if (!s.loading)
			d = disks[i];
		s.text(d.name);
		s.values(d.size, d.seconds, d.nanoseconds);
		if (s.loading)
			disks.push_back(d);
	}
}

static bool disks_fit(const std::vector<disk_stamp> &disks, const std::string &folder)
{
	for (const disk_stamp &d : disks) {
		disk_stamp now;
		if (!get_stamp(folder + "/" + d.name, now) || now.size != d.size ||
			now.seconds != d.seconds || now.nanoseconds != d.nanoseconds)
			return false;
	}
	return true;
}

static bool read_file(const std::string &path, std::string &data, size_t most)
{
	const int fd = open(path.c_str(), O_RDONLY);
	if (fd < 0)
		return false;
	struct stat st;
	bool ok = fstat(fd, &st) == 0;
	if (ok) {
		data.resize(std::min<size_t>(st.st_size, most));
		size_t at = 0;
		while (at < data.size()) {
			const ssize_t n = read(fd, &data[at], data.size() - at);
			if (n <= 0)
				break;
			at += n;
		}
		ok = at == data.size();
	}
	close(fd);
	return ok;
}

// Never leaves half a file
static bool write_file(const std::string &path, const std::string &data)
{
	const std::string part = path + ".part";
	const int fd = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return false;
	size_t at = 0;
	while (at < data.size()) {
		const ssize_t n = write(fd, data.data() + at, data.size() - at);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		at += n;
	}
	const bool ok = at == data.size() && fsync(fd) == 0;
	if (close(fd) == 0 && ok && rename(part.c_str(), path.c_str()) == 0)
		return true;
	unlink(part.c_str());
	return false;
}

bool CoreCanWake(const char *path, const char *disk_folder)
{
	std::string data;
	std::vector<disk_stamp> disks;
	if (!read_file(path, data, 64 * 1024))
		return false;
	SavedState s(data);
	disk_state(s, disks);
	return s.ok && disks_fit(disks, disk_folder);
}

static std::vector<std::string> disk_paths(void)
{
	std::vector<std::string> paths;
	for (const char *item : {"disk", "cdrom"}) {
		const char *path;
		for (int i = 0; (path = PrefsFindString(item, i)) != NULL; i++)
			paths.push_back(*path == '*' ? path + 1 : path);
	}
	return paths;
}

static void old_mac_state(SavedState &s)
{
	s.same(RAMSize);
	s.same(ROMSize);
	s.same(rom_sum);
	if (!s.ok)
		return;
	s.bytes(RAMBaseHost, RAMSize);
	s.bytes(ROMBaseHost, ROM_MAX_SIZE + SCRATCH_MEM_SIZE);
	s.bytes(XPRAM, XPRAM_SIZE);
	void (*const parts[])(SavedState &) = {
		VideoState, VideoDeviceState, SonyState, DiskState, CDROMState, SCSIState, ExtFSState, TimerState,
		MicrosecondsState, ADBState, VIAState, SCCState, SerialState, EtherState, EtherDeviceState, AudioState,
		AudioDeviceState, HostMenusState, LowLaunchState, StickyMenusState, ScrollState, ModernLookState, TabletState, FPUState, CPUState
	};
	for (auto part : parts)
		if (s.ok)
			part(s);
}

// Reasons are for the user
static const char *wake_up(void)
{
	std::string data;
	std::vector<disk_stamp> disks;
	if (!read_file(sleep_path, data, SIZE_MAX))
		return "Its sleep file can't be read.";
	SavedState s(data);
	disk_state(s, disks);
	if (!s.ok)
		return "It was put to sleep by another version of Beige Box.";
	const std::vector<std::string> paths = disk_paths();
	bool fit = paths.size() == disks.size();
	for (size_t i = 0; i < paths.size() && fit; i++) {
		disk_stamp now;
		fit = get_stamp(paths[i], now) && now.name == disks[i].name && now.size == disks[i].size &&
			now.seconds == disks[i].seconds && now.nanoseconds == disks[i].nanoseconds;
	}
	if (!fit)
		return "One of its disks has changed since it went to sleep.";
	old_mac_state(s);
	if (!s.finished())
		return "It was put to sleep by another version of Beige Box, or with other settings.";
	SetInterruptFlag(INTFLAG_60HZ);
	return NULL;
}

// Between two instructions
void SleepNow(bool outermost)
{
	int what = request;
	if (what == NOTHING || (what != TURN_OFF && !outermost))
		return;
	if (!request.compare_exchange_strong(what, NOTHING))
		return;
	SleepWanted = false;
	if (what == TURN_OFF)
		QuitEmulator();

	std::vector<disk_stamp> disks;
	bool ok = true;
	for (const std::string &path : disk_paths()) {
		disk_stamp d;
		if (what == SLEEP) {
			const int fd = open(path.c_str(), O_RDONLY);
			if (fd >= 0) {
				fsync(fd);
				close(fd);
			}
		}
		ok &= get_stamp(path, d);
		disks.push_back(d);
	}
	__block SavedState s;
	s.data.reserve(RAMSize + ROM_MAX_SIZE + CORE_FRAME_BUFFER_SIZE / 4);
	SerialPause();
	disk_state(s, disks);
	old_mac_state(s);
	ok &= s.ok;

	if (what == REMEMBER) {
		SerialGoOn();
		const std::string path = sleep_path;
		if (ok)
			dispatch_async(files(), ^{ write_file(path, s.data); });
		return;
	}
	if (ok) {
		__block bool written = false;
		dispatch_sync(files(), ^{ written = write_file(sleep_path, s.data); });
		ok = written;
	}
	if (ok) {
		slept = true;
		ExtFSCloseForks();
		if (asleep)
			dispatch_semaphore_signal(asleep);
		QuitEmulator();
	}
	SerialGoOn();
	AppSleepFailed("Beige Box could not write its memory to a file. Is the iPad full?");
}

static void ask_for(int what)
{
	CoreUse use;
	if (!use.ok)
		return;
	request = what;
	SleepWanted = true;
	TriggerInterrupt();			// So that it looks
}

void CoreSleep(void) { ask_for(SLEEP); }
void CoreRemember(void) { ask_for(REMEMBER); }
void CoreTurnOff(void) { ask_for(TURN_OFF); }

bool CoreCancelSleep(void)
{
	int what = SLEEP;
	return request.compare_exchange_strong(what, NOTHING);
}

bool CoreSleepAndWait(double seconds)
{
	asleep = dispatch_semaphore_create(0);
	{
		CoreUse use;
		if (!use.ok)
			return true;
	}
	CoreSleep();
	return dispatch_semaphore_wait(asleep, dispatch_time(DISPATCH_TIME_NOW, seconds * NSEC_PER_SEC)) == 0;
}


/*
 *  Start and end
 */

static bool load_rom(void)
{
	const char *path = PrefsFindString("rom");
	const int fd = path ? open(path, O_RDONLY) : -1;
	if (fd < 0) {
		ErrorAlert(STR_NO_ROM_FILE_ERR);
		return false;
	}
	ROMSize = lseek(fd, 0, SEEK_END);
	const bool size_ok = ROMSize == 64 * 1024 || ROMSize == 128 * 1024 || ROMSize == 256 * 1024 ||
		ROMSize == 512 * 1024 || ROMSize == 1024 * 1024;
	const bool ok = size_ok && pread(fd, ROMBaseHost, ROMSize, 0) == (ssize_t)ROMSize;
	close(fd);
	if (!ok)
		ErrorAlert(size_ok ? STR_ROM_FILE_READ_ERR : STR_ROM_SIZE_ERR);
	return ok;
}

static void *emul_func(void *)
{
	pthread_setname_np("Old Mac");
	emul_thread = pthread_self();
	srand(time(NULL));
	tzset();

	int argc = 1;
	char name[] = "BeigeBox", *args[] = {name, NULL}, **argv = args;
	PrefsInit(NULL, argc, argv);
	SysInit();

	if (!sigsegv_install_handler(sigsegv_handler)) {
		ErrorAlert("Beige Box could not set up its handling of memory errors.");
		QuitEmulator();
	}

	RAMSize = PrefsFindInt32("ramsize");
	if (RAMSize <= 1000)
		RAMSize *= 1024 * 1024;
	RAMSize &= 0xfff00000;
	if (RAMSize < 1024 * 1024)
		RAMSize = 1024 * 1024;
	if (RAMSize > 512 * 1024 * 1024)
		RAMSize = 512 * 1024 * 1024;
	if (!allocate_memory()) {
		ErrorAlert(STR_NO_MEM_ERR);
		QuitEmulator();
	}

	if (!load_rom() || !InitAll(NULL))
		QuitEmulator();
	rom_sum = sum(ROMBaseHost, ROM_MAX_SIZE);
	if (wake) {
		const char *problem = wake_up();
		if (problem) {
			ErrorAlert(problem);
			QuitEmulator();
		}
	}
	AppMIDIReady();

	pthread_attr_t attr;
	Set_pthread_attr(&attr, 1);
	tick_thread_active = pthread_create(&tick_thread, &attr, tick_func, NULL) == 0;
	memcpy(last_xpram, XPRAM, XPRAM_SIZE);
	pthread_mutex_lock(&use_lock);
	running = true;
	pthread_mutex_unlock(&use_lock);
	xpram_thread_active = pthread_create(&xpram_thread, NULL, xpram_func, NULL) == 0;

	if (wake)
		m68k_execute();
	else
		Start680x0();
	QuitEmulator();
	return NULL;
}

void CoreStart(const char *prefs_path, const char *path, bool wake_it)
{
	if (memory)
		vm_deallocate(mach_task_self(), memory, memory_size);
	memory = 0;
	reset_variables();
	InterruptFlags = 0;
	SleepWanted = false;
	request = NOTHING;
	threads_cancel = tick_thread_active = xpram_thread_active = false;
	tick_inhibit = slept = false;
	last_error.clear();
	sleep_path = path;
	wake = wake_it;

	UserPrefsPath = prefs_path;
	pthread_attr_t attr;
	Set_pthread_attr(&attr, 1);
	pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);		// As a Mac app's main thread has
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	pthread_t t;
	pthread_create(&t, &attr, emul_func, NULL);
	pthread_attr_destroy(&attr);
}

// In the old Mac's thread, which ends here. The app stays, to say so
void QuitEmulator(void)
{
	pthread_mutex_lock(&use_lock);
	const bool was_running = running;
	running = false;
	pthread_mutex_unlock(&use_lock);
	Exit680x0();
	threads_cancel = true;
	if (tick_thread_active)
		pthread_join(tick_thread, NULL);
	if (xpram_thread_active)
		pthread_join(xpram_thread, NULL);
	ExitAll();
	SysExit();
	PrefsExit();
	if (was_running && !slept)			// It has nothing to go back to now
		dispatch_sync(files(), ^{ unlink(sleep_path.c_str()); });
	// CoreStart() frees its memory: until then, the app may draw the screen
	if (slept)
		AppMacEnded(CORE_ASLEEP, NULL);
	else if (last_error.empty())
		AppMacEnded(CORE_SHUT_DOWN, NULL);
	else
		AppMacEnded(wake && !was_running ? CORE_DID_NOT_WAKE : CORE_FAILED, last_error.c_str());
	pthread_exit(NULL);
}


/*
 *  Alerts
 */

void ErrorAlert(const char *text)		// QuitEmulator() comes next
{
	fprintf(stderr, "Error: %s\n", text);
	if (last_error.empty())
		last_error = text;
}

void WarningAlert(const char *text)
{
	fprintf(stderr, "Warning: %s\n", text);
	AppWarning(text);
}

// A file that the app asked the old Mac to open isn't there. The iPad app never asks
void GuestFileNotFound(const std::string &) {}

bool ChoiceAlert(const char *text, const char *pos, const char *neg)
{
	return false;
}
