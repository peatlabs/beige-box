/*
 *  main_ios.cpp - Startup, threads and interrupts of the PowerPC emulator for iPadOS
 *
 *  Beige Box (C) 2026, based on SheepShaver (C) 1997-2008 Christian Bauer and Marc Hellwig
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#define BEIGEBOX_KEEPS_VARIABLES		// So those here are set again in CoreStart()
#include "sysdeps.h"

#include <mach/mach.h>
#include <mach/vm_map.h>
#include <pthread/qos.h>
#include <algorithm>
#include <atomic>
#include <string>

#include "cpu_emulation.h"
#include "emul_op.h"
#include "main.h"
#include "prefs.h"
#include "rom_patches.h"
#include "sigsegv.h"
#include "sys.h"
#include "thunks.h"
#include "timer.h"
#include "user_strings.h"
#include "video.h"
#include "vm_alloc.h"
#include "xlowmem.h"
#include "xpram.h"
#include "ios_core.h"
#include "reset_variables.h"
#include "saved_state.h"
#include "sleep_ios.h"

#define DEBUG 0
#include "debug.h"

extern std::string UserPrefsPath;
extern void emul_ppc(uint32 start);
extern void init_emul_ppc(void);
extern void exit_emul_ppc(void);
extern void resume_emul_ppc(void);
extern sigsegv_return_t sigsegv_handler(sigsegv_info_t *sip);

// The old Mac's addresses
const uint32 RAM_BASE = 0x10000000;
const uint32 ROM_BASE = 0x50000000;
const uint32 SIG_STACK_SIZE = 0x10000;
const uint32 FRAME_BUFFER_BASE = 0x70000000;
const uint32_t CORE_FRAME_BUFFER_SIZE = 32 * 1024 * 1024;

uintptr VMBaseDiff = 0;
uint32 RAMBase, RAMSize, ROMBase, ROMEnd, KernelDataAddr, BootGlobsAddr, DRCacheAddr;
uint8 *RAMBaseHost, *ROMBaseHost;
uint32 PVR;
int64 CPUClockSpeed, BusClockSpeed, TimebaseSpeed;
char *vde_sock;
uint8_t *CoreFrameBuffer = NULL;
bool tick_inhibit;

uint32 SheepMem::page_size;
uintptr SheepMem::zero_page, SheepMem::base, SheepMem::proc, SheepMem::data;

static uintptr sig_stack;
static pthread_t tick_thread, nvram_thread;
static bool tick_thread_active, nvram_thread_active;
static volatile bool threads_cancel;
static uint8 last_xpram[XPRAM_SIZE];
static pthread_mutex_t xpram_lock = PTHREAD_MUTEX_INITIALIZER, use_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile bool running;
static std::string last_error;
static vm_address_t memory = 0;
static const vm_size_t MEMORY_SIZE = 0x100000000ULL;


/*
 *  Memory. All 4 GB are reserved, and only the parts that are there can be used. Accesses
 *  to the rest fault, and sigsegv_handler() skips them
 */

static bool use_memory(uint32 address, uint32 size)
{
	const uintptr page = vm_page_size;
	const uintptr from = address & -page, to = ((uintptr)address + size + page - 1) & -page;
	return vm_protect(mach_task_self(), VMBaseDiff + from, to - from, FALSE, VM_PROT_READ | VM_PROT_WRITE) == KERN_SUCCESS;
}

static bool allocate_memory(void)
{
	const vm_size_t whole = MEMORY_SIZE + vm_page_size;
	vm_address_t base = 0;
	if (vm_allocate(mach_task_self(), &base, whole, VM_FLAGS_ANYWHERE) != KERN_SUCCESS)
		return false;
	vm_protect(mach_task_self(), base, whole, FALSE, VM_PROT_NONE);
	VMBaseDiff = memory = base;
	if (!use_memory(0, 0x3000) || !use_memory(RAM_BASE, RAMSize) ||
		!use_memory(ROM_BASE, ROM_AREA_SIZE + SIG_STACK_SIZE) || !use_memory(KERNEL_DATA_BASE, KERNEL_AREA_SIZE) ||
		!use_memory(FRAME_BUFFER_BASE, CORE_FRAME_BUFFER_SIZE))
		return false;

	// The kernel's data is at two addresses
	const uintptr page = vm_page_size;
	vm_address_t second = base + (KERNEL_DATA2_BASE & -page);
	vm_prot_t now, most;
	if ((KERNEL_DATA_BASE - KERNEL_DATA2_BASE) % page || vm_remap(mach_task_self(), &second, page, 0,
			VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(), base + (KERNEL_DATA_BASE & -page), FALSE,
			&now, &most, VM_INHERIT_NONE) != KERN_SUCCESS)
		return false;

	RAMBase = RAM_BASE;
	RAMBaseHost = Mac2HostAddr(RAMBase);
	ROMBase = ROM_BASE;
	ROMBaseHost = Mac2HostAddr(ROMBase);
	ROMEnd = ROM_BASE + ROM_AREA_SIZE;
	KernelDataAddr = KERNEL_DATA_BASE;
	CoreFrameBuffer = Mac2HostAddr(FRAME_BUFFER_BASE);
	return true;
}

bool SheepMem::Init(void)
{
	page_size = getpagesize();
	base = proc = ROMEnd + SIG_STACK_SIZE;
	if (!use_memory(base, size))
		return false;
	zero_page = base + size / 2;
	if (vm_protect(Mac2HostAddr(zero_page), page_size, VM_PAGE_READ) < 0)
		return false;
	sig_stack = ROMEnd;
	data = base + size;
	return true;
}

void SheepMem::Exit(void) {}

uintptr SignalStackBase(void)
{
	return sig_stack + SIG_STACK_SIZE;
}

void MakeExecutable(int, uint32 start, uint32 length)
{
	if (start < ROMBase || start >= ROMBase + ROM_SIZE)
		FlushCodeCache(start, start + length);
}


/*
 *  Threads
 */

void Set_pthread_attr(pthread_attr_t *attr, int priority)
{
	pthread_attr_init(attr);
	pthread_attr_set_qos_class_np(attr, priority > 0 ? QOS_CLASS_USER_INTERACTIVE : QOS_CLASS_USER_INITIATED, 0);
}

static void *tick_func(void *)
{
	pthread_setname_np("Old Mac's 60 Hz");
	int count = 0;
	uint64 next = GetTicks_usec();
	while (!threads_cancel) {
		next += 16625;
		const int64 delay = next - GetTicks_usec();
		if (delay > 0)
			Delay_usec(delay);
		else if (delay < -16625)
			next = GetTicks_usec();
		if (tick_inhibit)
			continue;
		if (++count > 60) {
			count = 0;
			WriteMacInt32(0x20c, TimerDateTime());
		}
		if (ReadMacInt32(XLM_IRQ_NEST) == 0) {
			SetInterruptFlag(INTFLAG_VIA);
			TriggerInterrupt();
		}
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

static void *nvram_func(void *)
{
	while (!threads_cancel) {
		for (int i = 0; i < 600 && !threads_cancel; i++)
			Delay_usec(50000);
		CoreSavePRAM();
	}
	return NULL;
}


#ifdef BEIGEBOX_SPEED_TEST
// Writes a line for every second: time since the start, how busy the old Mac's processor was,
// and how many millions of instructions it runs in a second of work
extern uint64 beigebox_instructions;
static mach_port_t emul_thread;
static pthread_t speed_thread;
static bool speed_thread_active;

static double busy_time(void)
{
	thread_basic_info_data_t info;
	mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT;
	if (thread_info(emul_thread, THREAD_BASIC_INFO, (thread_info_t)&info, &n) != KERN_SUCCESS)
		return 0;
	return info.user_time.seconds + info.system_time.seconds + (info.user_time.microseconds + info.system_time.microseconds) / 1e6;
}

static void *speed_func(void *)
{
	const std::string path = std::string(getenv("HOME")) + "/Documents/speed.txt";
	FILE *f = fopen(path.c_str(), "w");
	const uint64 start = GetTicks_usec();
	uint64 time = start, count = beigebox_instructions;
	double busy = busy_time();
	while (f && !threads_cancel) {
		for (int i = 0; i < 20 && !threads_cancel; i++)
			Delay_usec(50000);
		const uint64 time2 = GetTicks_usec(), count2 = beigebox_instructions;
		const double busy2 = busy_time();
		fprintf(f, "%6.1f s  busy %3.0f%%  %6.1f MIPS\n", (time2 - start) / 1e6, (busy2 - busy) * 1e8 / (time2 - time),
			busy2 > busy ? (count2 - count) / (busy2 - busy) / 1e6 : 0);
		fflush(f);
		time = time2; count = count2; busy = busy2;
	}
	if (f)
		fclose(f);
	return NULL;
}

// Notes about a crash of the old Mac, which also ends the app
extern uint32 beigebox_timers[64][10], beigebox_timer_calls;

static bool can_read(uint32 a)
{
	return (a >= RAMBase && a - RAMBase < RAMSize - 4) || (a >= ROMBase && a - ROMBase < ROM_AREA_SIZE - 4) || a < 0x2ffc ||
		(a >= ROMEnd && a - ROMEnd < SIG_STACK_SIZE - 4);
}

static void write_words(FILE *f, const char *name, uint32 a, int n)
{
	fprintf(f, "%s %08x:", name, a);
	for (int i = 0; i < n && can_read(a + i * 4); i++)
		fprintf(f, "%s%08x", i % 8 ? " " : "\n  ", ReadMacInt32(a + i * 4));
	fprintf(f, "\n");
}

extern void PPCRegisters(uint32 *gpr, uint32 &pc, uint32 &lr, uint32 &ctr);

static sigsegv_return_t fault_handler(sigsegv_info_t *sip)
{
	const sigsegv_return_t r = sigsegv_handler(sip);
	if (r != SIGSEGV_RETURN_FAILURE)
		return r;
	FILE *f = fopen((std::string(getenv("HOME")) + "/Documents/crash.txt").c_str(), "w");
	if (f == NULL)
		return r;
	uint32 g[32], pc, lr, ctr;
	PPCRegisters(g, pc, lr, ctr);
	fprintf(f, "fault at %llx\npc %08x lr %08x ctr %08x mode %d\n", (uint64)sigsegv_get_fault_address(sip) - VMBaseDiff, pc, lr, ctr, ReadMacInt32(XLM_RUN_MODE));
	for (int i = 0; i < 32; i++)
		fprintf(f, "r%d %08x%s", i, g[i], i % 8 == 7 ? "\n" : "  ");
	char name[32] = "";
	for (int i = 0; i < std::min<int>(ReadMacInt8(0x910), 31); i++)
		name[i] = ReadMacInt8(0x911 + i);
	fprintf(f, "program %s, system heap %08x, application heap %08x\n", name, ReadMacInt32(0x2a6), ReadMacInt32(0x2aa));
	fflush(f);
	for (uint32 i = beigebox_timer_calls > 64 ? beigebox_timer_calls - 64 : 0; i < beigebox_timer_calls; i++) {
		const uint32 *t = beigebox_timers[i % 64];
		fprintf(f, "timer %u task %08x addr %08x:", i, t[0], t[1]);
		for (int j = 2; j < 10; j++)
			fprintf(f, " %08x", t[j]);
		fprintf(f, "\n");
	}
	fflush(f);
	const uint32 task = beigebox_timers[(beigebox_timer_calls - 1) % 64][0];
	write_words(f, "last task", task - 64, 48);
	write_words(f, "stack", g[1], 128);
	write_words(f, "68k code", g[24] - 64, 40);
	write_words(f, "lr", (lr & ~3) - 64, 32);
	write_words(f, "ctr", (ctr & ~3) - 64, 32);
	fclose(f);
	return r;
}
#endif


/*
 *  Mutexes and interrupts
 */

struct B2_mutex {
	pthread_mutex_t m;
};

B2_mutex *B2_create_mutex(void)
{
	B2_mutex *mutex = new B2_mutex;
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_INHERIT);
	pthread_mutex_init(&mutex->m, &attr);
	pthread_mutexattr_destroy(&attr);
	return mutex;
}

void B2_lock_mutex(B2_mutex *mutex) { pthread_mutex_lock(&mutex->m); }
void B2_unlock_mutex(B2_mutex *mutex) { pthread_mutex_unlock(&mutex->m); }

void B2_delete_mutex(B2_mutex *mutex)
{
	pthread_mutex_destroy(&mutex->m);
	delete mutex;
}

int atomic_add(int *var, int v) { return __atomic_fetch_add(var, v, __ATOMIC_SEQ_CST); }
int atomic_and(int *var, int v) { return __atomic_fetch_and(var, v, __ATOMIC_SEQ_CST); }
int atomic_or(int *var, int v) { return __atomic_fetch_or(var, v, __ATOMIC_SEQ_CST); }

volatile uint32 InterruptFlags = 0;
void SetInterruptFlag(uint32 flag) { atomic_or((int *)&InterruptFlags, flag); }
void ClearInterruptFlag(uint32 flag) { atomic_and((int *)&InterruptFlags, ~flag); }
void DisableInterrupt(void) { WriteMacInt32(XLM_IRQ_NEST, int32(ReadMacInt32(XLM_IRQ_NEST)) + 1); }
void EnableInterrupt(void) { WriteMacInt32(XLM_IRQ_NEST, int32(ReadMacInt32(XLM_IRQ_NEST)) - 1); }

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

// Not in saved_state.h, as Basilisk II has other parts
extern void TimebaseState(SavedState &s);
extern void MacOSUtilState(SavedState &s);
extern void NameRegistryState(SavedState &s);
extern void VideoGuestState(SavedState &s);
extern void SerialDriverState(SavedState &s);

static const uint32 STATE_VERSION = 2;		// To be changed with everything in here and in SheepShaver's parts

static bool wake = false;
static uint64 rom_sum;						// Of the ROM with this version's patches, and our procedures

// Much of the memory is empty, and the file would be as large as all of it
static void memory_state(SavedState &s, uint32 address, uint32 size)
{
	const uint32 PAGE = 4096;
	uint8 *p = Mac2HostAddr(address);
	const uint32 count = size / PAGE;
	std::string used(count, 0);
	for (uint32 i = 0; i < count; i++) {
		const uint8 *q = p + i * PAGE;
		used[i] = q[0] != 0 || memcmp(q, q + 1, PAGE - 1) != 0;
	}
	const std::string now = used;
	s.text(used);
	if (used.size() != count)
		s.ok = false;
	for (uint32 i = 0; i < count && s.ok; ) {
		uint32 n = i + 1;
		while (n < count && used[n] == used[i])
			n++;
		if (used[i])
			s.bytes(p + i * PAGE, (n - i) * PAGE);
		else
			for (uint32 j = i; j < n; j++)
				if (now[j])
					memset(p + j * PAGE, 0, PAGE);
		i = n;
	}
}

// Procedures from now on come after those that the old Mac may know. The few that are made when
// they are first needed (BUILD_SHEEPSHAVER_PROCEDURE) are made again
void SheepMem::State(SavedState &s)
{
	s.same(data);							// Nothing temporary is in use
	s.value(proc);
	memory_state(s, base, size / 2);		// Between them is the empty page, which is read-only
	memory_state(s, zero_page + page_size, size / 2 - page_size);
}

// Of the procedures that every start makes
uint64 SheepMem::Sum(void)
{
	return SleepSum(Mac2HostAddr(base), proc - base);
}

void OldMacState(SavedState &s)
{
	s.same(STATE_VERSION);
	s.same(RAMSize);
	s.same(rom_sum);
	if (!s.ok)
		return;
	uint32 flags = InterruptFlags & ~(INTFLAG_AUDIO | INTFLAG_ETHER);	// Those come from the host
	s.value(flags);
	memory_state(s, 0, 0x3000);
	memory_state(s, RAMBase, RAMSize);
	memory_state(s, KernelDataAddr, KERNEL_AREA_SIZE);
	memory_state(s, sig_stack, SIG_STACK_SIZE);
	SheepMem::State(s);
	s.bytes(XPRAM, XPRAM_SIZE);
	void (*const parts[])(SavedState &) = {
		MacOSUtilState, NameRegistryState, VideoState, VideoDeviceState, VideoGuestState, SonyState, DiskState,
		CDROMState, SCSIState, ExtFSState, TimerState, MicrosecondsState, TimebaseState, ADBState, SerialDriverState,
		SerialState, EtherState, EtherDeviceState, AudioState, AudioDeviceState, ScrollState, TabletState, CPUState
	};
	for (auto part : parts)
		if (s.ok)
			part(s);
	if (s.loading && s.ok)
		SetInterruptFlag(flags | INTFLAG_VIA);
}


/*
 *  Start and end
 */

static bool load_rom(void)
{
	const char *path = PrefsFindString("rom");
	const int fd = path ? open(path, O_RDONLY) : -1;
	if (fd < 0) {
		ErrorAlert(GetString(STR_NO_ROM_FILE_ERR));
		return false;
	}
	std::string rom(ROM_SIZE, 0);
	const ssize_t size = read(fd, &rom[0], ROM_SIZE);
	close(fd);
	if (size > 0 && DecodeROM((uint8 *)&rom[0], size))
		return true;
	ErrorAlert(GetString(STR_ROM_SIZE_ERR));
	return false;
}

static void *emul_func(void *)
{
	pthread_setname_np("Old Mac");
	srand(time(NULL));
	tzset();
	int argc = 1;
	char name[] = "BeigeBox", *args[] = {name, NULL}, **argv = args;
	PrefsInit(NULL, argc, argv);
	vm_init();
	SysInit();

	PVR = 0x000c0000;				// A G4, as on the Mac
	CPUClockSpeed = BusClockSpeed = 100000000;
	TimebaseSpeed = 25000000;
	RAMSize = PrefsFindInt32("ramsize");
	if (RAMSize <= 1000)
		RAMSize *= 1024 * 1024;
	RAMSize = std::min<uint32>(std::max<uint32>(RAMSize & 0xfff00000, 16 << 20), 512 << 20);

#ifdef BEIGEBOX_SPEED_TEST
	const sigsegv_fault_handler_t handler = fault_handler;
#else
	const sigsegv_fault_handler_t handler = sigsegv_handler;
#endif
	if (!sigsegv_install_handler(handler) || !allocate_memory() || !SheepMem::Init()) {
		ErrorAlert("There is not enough memory for this old Mac.");
		QuitEmulator();
	}
	if (!load_rom() || !InitAll(NULL))
		QuitEmulator();
	vm_protect(ROMBaseHost, ROM_AREA_SIZE, VM_PAGE_READ);
	rom_sum = SleepSum(ROMBaseHost, ROM_AREA_SIZE, SheepMem::Sum());
	init_emul_ppc();
	if (wake) {
		const char *problem = SleepWakeUp();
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
	nvram_thread_active = pthread_create(&nvram_thread, NULL, nvram_func, NULL) == 0;

#ifdef BEIGEBOX_SPEED_TEST
	emul_thread = mach_thread_self();
	speed_thread_active = pthread_create(&speed_thread, NULL, speed_func, NULL) == 0;
#endif
	if (wake)
		resume_emul_ppc();
	else
		emul_ppc(ROMBase + 0x310000);
	QuitEmulator();
	return NULL;
}

void CoreFree(void)
{
	exit_emul_ppc();				// It was still in use in QuitEmulator()
	if (memory)
		vm_deallocate(mach_task_self(), memory, MEMORY_SIZE + vm_page_size);
	memory = 0;
}

void CoreStart(const char *prefs_path, const char *path, bool wake_it)
{
	CoreFree();
	reset_variables();
	InterruptFlags = 0;
	threads_cancel = tick_thread_active = nvram_thread_active = false;
	tick_inhibit = false;
	last_error.clear();
	SleepReset(path);
	wake = wake_it;
#ifdef BEIGEBOX_SPEED_TEST
	speed_thread_active = false;
	beigebox_timer_calls = 0;
#endif

	UserPrefsPath = prefs_path;
	pthread_attr_t attr;
	Set_pthread_attr(&attr, 1);
	pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	pthread_t t;
	pthread_create(&t, &attr, emul_func, NULL);
	pthread_attr_destroy(&attr);
}

// In the old Mac's thread, which ends here
void QuitEmulator(void)
{
	pthread_mutex_lock(&use_lock);
	const bool was_running = running;
	running = false;
	pthread_mutex_unlock(&use_lock);
	threads_cancel = true;
	if (tick_thread_active)
		pthread_join(tick_thread, NULL);
	if (nvram_thread_active)
		pthread_join(nvram_thread, NULL);
#ifdef BEIGEBOX_SPEED_TEST
	if (speed_thread_active)
		pthread_join(speed_thread, NULL);
#endif
	ExitAll();
	// CoreStart() frees its memory: until then, the app may draw the screen
	SysExit();
	PrefsExit();
	if (was_running && !SleepWorked())	// It has nothing to go back to now
		SleepForget();
	if (SleepWorked())
		AppMacEnded(CORE_ASLEEP, NULL);
	else if (last_error.empty())
		AppMacEnded(CORE_SHUT_DOWN, NULL);
	else
		AppMacEnded(wake && !was_running ? CORE_DID_NOT_WAKE : CORE_FAILED, last_error.c_str());
	pthread_exit(NULL);
}


void Dump68kRegs(M68kRegisters *r)
{
	for (int i = 0; i < 8; i++)
		fprintf(stderr, "d%d %08x  a%d %08x\n", i, r->d[i], i, r->a[i]);
}

// For prefs.cpp: the Mac's versions change its menus
void prefs_init(void) {}
void prefs_exit(void) {}


/*
 *  Alerts
 */

void ErrorAlert(const char *text)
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

void GuestFileNotFound(const std::string &) {}
bool ChoiceAlert(const char *, const char *, const char *) { return false; }
