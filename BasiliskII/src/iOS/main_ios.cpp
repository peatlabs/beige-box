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

#include <mach/mach.h>
#include <pthread/qos.h>
#include <algorithm>
#include <string>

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
#include "reset_variables.h"
#include "sleep_ios.h"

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
 *  Sleep (see sleep_ios.cpp)
 */

static bool wake = false;
static uint64 rom_sum;						// Of the ROM with this version's patches

void OldMacState(SavedState &s)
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
	rom_sum = SleepSum(ROMBaseHost, ROM_MAX_SIZE);
	if (wake) {
		const char *problem = SleepWakeUp();
		if (problem) {
			ErrorAlert(problem);
			QuitEmulator();
		}
		SetInterruptFlag(INTFLAG_60HZ);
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
	threads_cancel = tick_thread_active = xpram_thread_active = false;
	tick_inhibit = false;
	last_error.clear();
	SleepReset(path);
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
	if (was_running && !SleepWorked())	// It has nothing to go back to now
		SleepForget();
	// CoreStart() frees its memory: until then, the app may draw the screen
	if (SleepWorked())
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
