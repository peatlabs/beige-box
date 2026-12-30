/*
 *  Machine.mm - Beige Box for iPad: the old Mac's settings and files
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#import "App.h"
#import <AVFAudio/AVFAudio.h>
#include <atomic>
#include "DiskSize.h"
#include "ios_core.h"
#include "midi_coremidi.h"

static NSSet *extensions(NSString *s) { return [NSSet setWithArray:[s componentsSeparatedByString:@" "]]; }

static NSString *path_of(NSString *name);

static BOOL file_has(NSString *name, const char *bytes, size_t length, off_t offset)
{
	char b[16];
	const int fd = open(path_of(name).fileSystemRepresentation, O_RDONLY | O_CLOEXEC);
	const BOOL same = fd >= 0 && pread(fd, b, length, offset) == (ssize_t)length && !memcmp(b, bytes, length);
	if (fd >= 0)
		close(fd);
	return same;
}

// With everything that's in a CD's sectors: they begin with these bytes (see disk_rawcd.cpp)
static BOOL is_raw_cd(NSString *name) { return file_has(name, "\0\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\0", 12, 0); }

static BOOL is_iso(NSString *name) { return file_has(name, "CD001", 5, 0x8001); }

static BOOL is_cd(NSString *name)
{
	NSString *ext = name.pathExtension.lowercaseString;
	return [extensions(@"iso toast cdr") containsObject:ext] || ([extensions(@"bin img image") containsObject:ext] && (is_raw_cd(name) || is_iso(name)));
}

// Many other things are called .bin, too, such as old Mac files in MacBinary format
static BOOL is_bin_disk(NSString *name)
{
	return [name.pathExtension.lowercaseString isEqualToString:@"bin"] &&
		(is_raw_cd(name) || is_iso(name) || file_has(name, "ER", 2, 0) || file_has(name, "BD", 2, 0x400) || file_has(name, "H+", 2, 0x400));
}

static BOOL is_dmg(NSString *ext) { return [ext isEqualToString:@"dmg"]; }

static Machine *running;

#ifdef BEIGEBOX_POWERPC
static const int DEFAULT_MEMORY = 512;		// With 128, Mac OS can't load TCP/IP once MacSurf runs
#else
static const int DEFAULT_MEMORY = 32;
#endif

@implementation Machine {
	NSURL *_folder;
	NSMutableDictionary *_settings;
}

static NSURL *support_folder(NSString *name)
{
	NSFileManager *fm = NSFileManager.defaultManager;
	NSURL *support = [fm URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
	return [support URLByAppendingPathComponent:name];
}

static NSURL *documents(void)
{
	return [NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
}

static NSString *path_of(NSString *name)
{
	return [documents() URLByAppendingPathComponent:name].path;
}


/*
 *  Machines
 */

// Version 0.1 had one machine, with its settings in the app's preferences
static void convert_first_machine(NSURL *machines)
{
	NSFileManager *fm = NSFileManager.defaultManager;
	NSURL *old = support_folder(@"Machine");
	if (![fm fileExistsAtPath:old.path])
		return;
	NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
	NSMutableDictionary *s = [NSMutableDictionary dictionary];
	s[@"Name"] = @"Macintosh";
	s[@"Created"] = NSDate.date;
	for (NSString *key in @[@"ROM", @"Memory", @"Screen", @"StartupDisk", @"UnusedDisks"])
		s[key] = [d objectForKey:key];
	if ([s writeToURL:[old URLByAppendingPathComponent:@"settings.plist"] error:nil])
		[fm moveItemAtURL:old toURL:[machines URLByAppendingPathComponent:NSUUID.UUID.UUIDString] error:nil];
}

+ (NSMutableArray<Machine *> *)list
{
	static NSMutableArray *list;
	if (list)
		return list;
	list = [NSMutableArray array];
	NSFileManager *fm = NSFileManager.defaultManager;
	[fm createDirectoryAtPath:path_of(@"Shared") withIntermediateDirectories:YES attributes:nil error:nil];
	NSURL *machines = support_folder(@"Machines");
	[fm createDirectoryAtURL:machines withIntermediateDirectories:YES attributes:nil error:nil];
	convert_first_machine(machines);
	for (NSURL *folder in [fm contentsOfDirectoryAtURL:machines includingPropertiesForKeys:nil options:0 error:nil]) {
		Machine *m = [[Machine alloc] initWithFolder:folder];
		if (m)
			[list addObject:m];
	}
	[list sortUsingComparator:^NSComparisonResult(Machine *a, Machine *b) {
		return [a->_settings[@"Created"] compare:b->_settings[@"Created"]];
	}];
	return list;
}

+ (NSArray<Machine *> *)all
{
	return self.list.count ? self.list : @[self.make];
}

+ (Machine *)running { return running; }

+ (Machine *)make
{
	NSMutableSet *names = [NSMutableSet set];
	for (Machine *m in self.list)
		[names addObject:m.name];
	NSString *name = @"Macintosh";
	for (int i = 2; [names containsObject:name]; i++)
		name = [NSString stringWithFormat:@"Macintosh %d", i];
	Machine *m = [Machine new];
	m->_folder = [support_folder(@"Machines") URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
	m->_settings = [@{@"Name": name, @"Created": NSDate.date, @"Memory": @(DEFAULT_MEMORY)} mutableCopy];
	[NSFileManager.defaultManager createDirectoryAtURL:m->_folder withIntermediateDirectories:YES attributes:nil error:nil];

	// Two machines with the same disk would get in each other's way
	NSMutableArray *others = [NSMutableArray array];
	for (NSString *d in m.disks)
		for (Machine *other in self.list)
			if ([other usesDisk:d] && ![others containsObject:d])
				[others addObject:d];
	m->_settings[@"UnusedDisks"] = others;
	[m save];
	[self.list addObject:m];
	return m;
}

- (instancetype)initWithFolder:(NSURL *)folder
{
	self = [super init];
	_folder = folder;
	_settings = [NSMutableDictionary dictionaryWithContentsOfURL:[folder URLByAppendingPathComponent:@"settings.plist"]];
	if (_settings[@"Created"] == nil)
		return nil;
	return self;
}

- (void)save
{
	[_settings writeToURL:[_folder URLByAppendingPathComponent:@"settings.plist"] error:nil];
}

- (void)set:(NSString *)key to:(id)value
{
	_settings[key] = value;
	[self save];
}

- (void)remove
{
	[NSFileManager.defaultManager removeItemAtURL:_folder error:nil];
	[Machine.list removeObject:self];
}

- (NSString *)name { return _settings[@"Name"] ?: @"Macintosh"; }
- (void)setName:(NSString *)name { [self set:@"Name" to:name]; }


/*
 *  Files
 */

static NSArray<NSString *> *files_with(BOOL (^test)(NSString *ext, unsigned long long size))
{
	NSMutableArray *found = [NSMutableArray array];
	NSFileManager *fm = NSFileManager.defaultManager;
	for (NSString *name in [fm contentsOfDirectoryAtPath:documents().path error:nil]) {
		NSDictionary *a = [fm attributesOfItemAtPath:path_of(name) error:nil];
		if (![name hasPrefix:@"."] && [a.fileType isEqualToString:NSFileTypeRegular] && test(name.pathExtension.lowercaseString, a.fileSize))
			[found addObject:name];
	}
	return [found sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
}

+ (NSArray<NSString *> *)roms
{
	return files_with(^BOOL(NSString *ext, unsigned long long size) {
#ifdef BEIGEBOX_POWERPC
		const BOOL fits = size == 4 * 1024 * 1024;
#else
		const BOOL fits = size == 512 * 1024 || size == 1024 * 1024;
#endif
		return fits ? [extensions(@"rom bin") containsObject:ext] || ext.length == 0 : NO;
	});
}

- (NSArray<NSString *> *)disks
{
	NSArray *roms = Machine.roms;
	NSArray *found = files_with(^BOOL(NSString *ext, unsigned long long size) {
		return is_dmg(ext) || (size >= 400 * 1024 && [extensions(@"dsk img image hda hfv hfs raw iso toast cdr bin") containsObject:ext]);
	});
	NSString *first = _settings[@"StartupDisk"];
	NSMutableArray *disks = [NSMutableArray array];
	for (NSString *d in found)
		if (![roms containsObject:d] && (![d.pathExtension.lowercaseString isEqualToString:@"bin"] || is_bin_disk(d)))
			[disks insertObject:d atIndex:[d isEqualToString:first] ? 0 : disks.count];
	// Those from Mac OS X only have programs, so the old Mac shouldn't try them before its own disk
	for (NSString *d in found)
		if ([disks containsObject:d] && is_dmg(d.pathExtension.lowercaseString) && ![d isEqualToString:first]) {
			[disks removeObject:d];
			[disks addObject:d];
		}
	return disks;
}

- (NSString *)rom
{
	NSArray *roms = Machine.roms;
	NSString *chosen = _settings[@"ROM"];
	return chosen && [roms containsObject:chosen] ? chosen : roms.firstObject;
}

- (void)setRom:(NSString *)name { [self set:@"ROM" to:name]; }
- (int)memory { return [_settings[@"Memory"] intValue] ?: DEFAULT_MEMORY; }
- (void)setMemory:(int)mb { [self set:@"Memory" to:@(mb)]; }
- (CGSize)screenSize { return CGSizeFromString(_settings[@"Screen"] ?: @""); }
- (void)setScreenSize:(CGSize)size { [self set:@"Screen" to:NSStringFromCGSize(size)]; }

- (BOOL)usesDisk:(NSString *)name
{
	return ![_settings[@"UnusedDisks"] containsObject:name];
}

- (void)setDisk:(NSString *)name used:(BOOL)used
{
	NSMutableSet *unused = [NSMutableSet setWithArray:_settings[@"UnusedDisks"] ?: @[]];
	used ? [unused removeObject:name] : [unused addObject:name];
	[self set:@"UnusedDisks" to:unused.allObjects];
}

- (void)startUpFrom:(NSString *)name
{
	[self set:@"StartupDisk" to:name];
	[self setDisk:name used:YES];
}

+ (unsigned long long)sizeOfDisk:(NSString *)name
{
	return [NSFileManager.defaultManager attributesOfItemAtPath:path_of(name) error:nil].fileSize;
}

// A little below the round sizes, whose blocks would have to be twice as large
+ (NSArray<NSNumber *> *)largerSizesForDisk:(NSString *)name
{
	NSMutableArray *sizes = [NSMutableArray array];
	if (is_cd(name) || !DiskCanGrow(path_of(name).fileSystemRepresentation))
		return sizes;
	const unsigned long long now = [self sizeOfDisk:name];
	for (NSNumber *mb in @[@255, @511, @1023, @2047])
		if (mb.unsignedLongLongValue * 1024 * 1024 >= now + now / 4)
			[sizes addObject:mb];
	return sizes;
}

+ (NSString *)whyDiskCantGrow:(NSString *)name to:(unsigned long long)size
{
	for (Machine *m in Machine.all) {
		if (m == running && [m.lastDisks containsObject:name])
			return [NSString stringWithFormat:@"“%@” is using it. Shut it down first.", m.name];
		if (m.asleep && [m.lastDisks containsObject:name])
			return [NSString stringWithFormat:@"“%@” is asleep and uses it. Wake it up and shut it down first.", m.name];
	}
	// The old one stays until the new one is done. That one has holes, which fill up later
	NSNumber *space = nil;
	[documents() getResourceValue:&space forKey:NSURLVolumeAvailableCapacityForImportantUsageKey error:nil];
	if (space && space.unsignedLongLongValue < size + 200 * 1024 * 1024)
		return [NSString stringWithFormat:@"The iPad needs %@ of free space for it.",
			[NSByteCountFormatter stringFromByteCount:size + 200 * 1024 * 1024 countStyle:NSByteCountFormatterCountStyleFile]];
	return nil;
}

+ (void)growDisk:(NSString *)name to:(int)mb progress:(BOOL (^)(double))progress done:(void (^)(NSString *))done
{
	const unsigned long long size = mb * 1024ULL * 1024;
	NSString *why = [self whyDiskCantGrow:name to:size];
	if (why) {
		done(why);
		return;
	}
	UIApplication *app = UIApplication.sharedApplication;
	auto stop = std::make_shared<std::atomic<bool>>(false);
	auto told = std::make_shared<std::atomic<bool>>(false);
	auto out_of_time = std::make_shared<std::atomic<bool>>(false);
	__block UIBackgroundTaskIdentifier task = [app beginBackgroundTaskWithName:@"Larger disk" expirationHandler:^{
		*out_of_time = *stop = true;
		[app endBackgroundTask:task];
		task = UIBackgroundTaskInvalid;
	}];
	const BOOL idle = app.idleTimerDisabled;
	app.idleTimerDisabled = YES;
	NSString *path = path_of(name);
	NSString *larger = [NSTemporaryDirectory() stringByAppendingPathComponent:@"larger.dsk"];
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		const std::string error = DiskGrow(path.fileSystemRepresentation, larger.fileSystemRepresentation, size, [=](double part) {
			if (!told->exchange(true))
				dispatch_async(dispatch_get_main_queue(), ^{
					*told = false;
					if (!progress(part))
						*stop = true;
				});
			return !*stop;
		});
		const bool made = error.empty();
		dispatch_async(dispatch_get_main_queue(), ^{
			// Asked here once more, so nobody can stop it or start the old Mac in between
			const BOOL stopped = *stop || !progress(1);
			std::string e = error;
			// This replaces it in one step: there's always one or the other
			if (made && !stopped && rename(larger.fileSystemRepresentation, path.fileSystemRepresentation) != 0)
				e = strerror(errno);
			unlink(larger.fileSystemRepresentation);
			NSString *result = e.empty() && !stopped ? nil : stopped && *out_of_time ? @"iPadOS stopped it, because Beige Box was in the background. The disk is as it was." :
				stopped ? @"" : @(e.c_str());
			app.idleTimerDisabled = idle;
			if (task != UIBackgroundTaskInvalid)
				[app endBackgroundTask:task];
			done(result);
		});
	});
}

+ (void)add:(NSURL *)url done:(void (^)(NSString *, NSError *))done
{
	NSURL *folder = documents();
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		const BOOL scoped = [url startAccessingSecurityScopedResource];
		NSFileManager *fm = NSFileManager.defaultManager;
		// Never over a file that's there: it may be a disk with somebody's work on it
		NSString *base = url.lastPathComponent.stringByDeletingPathExtension, *ext = url.pathExtension;
		NSURL *to = [folder URLByAppendingPathComponent:url.lastPathComponent];
		for (int i = 2; [fm fileExistsAtPath:to.path]; i++) {
			NSString *name = [NSString stringWithFormat:@"%@ %d", base, i];
			to = [folder URLByAppendingPathComponent:ext.length ? [name stringByAppendingPathExtension:ext] : name];
		}
		__block NSError *error = nil;
		NSError *coordination = nil;		// Files in iCloud are downloaded first
		[[NSFileCoordinator new] coordinateReadingItemAtURL:url options:0 error:&coordination byAccessor:^(NSURL *from) {
			NSError *e = nil;
			if (![fm copyItemAtURL:from toURL:to error:&e])
				error = e;
			else	// Images from a locked folder or a download may be read-only
				[fm setAttributes:@{NSFilePosixPermissions: @0644} ofItemAtPath:to.path error:nil];
		}];
		if (scoped)
			[url stopAccessingSecurityScopedResource];
		NSError *result = coordination ?: error;
		dispatch_async(dispatch_get_main_queue(), ^{ done(to.lastPathComponent, result); });
	});
}


/*
 *  Sleep. While a machine sleeps, its settings have to stay the same
 */

// In a folder of its own, which isn't backed up: it's as large as the old Mac's memory
- (NSString *)sleepPath { return [_folder URLByAppendingPathComponent:@"Sleep/memory"].path; }
- (NSURL *)pictureURL { return [_folder URLByAppendingPathComponent:@"screen.jpg"]; }

- (BOOL)asleep
{
	return self != running && CoreCanWake(self.sleepPath.fileSystemRepresentation, documents().path.fileSystemRepresentation);
}

- (void)forgetSleep
{
	[NSFileManager.defaultManager removeItemAtPath:self.sleepPath error:nil];
	self.picture = nil;
}

- (UIImage *)picture { return [UIImage imageWithData:[NSData dataWithContentsOfURL:self.pictureURL]]; }

- (void)setPicture:(UIImage *)image
{
	if (image)
		[UIImageJPEGRepresentation(image, 0.8) writeToURL:self.pictureURL atomically:YES];
	else
		[NSFileManager.defaultManager removeItemAtURL:self.pictureURL error:nil];
}

// What it starts up with
- (NSArray<NSString *> *)usedDisks
{
	NSMutableArray *used = [NSMutableArray array];
	for (NSString *d in self.disks)
		if ([self usesDisk:d])
			[used addObject:d];			// Every CD gets a drive of its own
	return used;
}

// What it had since then: also those that were inserted
- (NSArray<NSString *> *)lastDisks
{
	NSArray *disks = _settings[@"Last"][@"Disks"] ?: @[];
	return [disks arrayByAddingObjectsFromArray:_settings[@"Inserted"] ?: @[]];
}

- (Machine *)sleeperWithDisk:(NSArray<NSString *> *)disks
{
	for (Machine *m in Machine.all) {
		if (m == self || !m.asleep)
			continue;
		for (NSString *d in m.lastDisks)
			if (!is_cd(d) && [disks containsObject:d])
				return m;
	}
	return nil;
}

- (Machine *)sleeperWithSameDisk { return [self sleeperWithDisk:self.usedDisks]; }


/*
 *  Inserting disks while it runs
 */

+ (BOOL)isCD:(NSString *)name { return is_cd(name); }

- (NSArray<NSString *> *)disksToInsert
{
	NSMutableArray *disks = [self.disks mutableCopy];
	for (const CoreDisk &d : CoreDisks())
		[disks removeObject:@(d.path.c_str()).lastPathComponent];
	return [disks sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
}

- (void)insertDisk:(NSString *)name
{
	Machine *other = [self sleeperWithDisk:@[name]];
	if (other) {
		ShowAlert([NSString stringWithFormat:@"“%@” is asleep and uses this disk", other.name],
			@"It would lose what it was doing. Wake it up and shut it down first.");
		return;
	}
	if (![self.lastDisks containsObject:name])
		[self set:@"Inserted" to:[_settings[@"Inserted"] ?: @[] arrayByAddingObject:name]];
	CoreInsertDisk(path_of(name).fileSystemRepresentation, is_cd(name));
}


/*
 *  Start
 */

- (BOOL)start:(CGSize)screen
{
	const BOOL wake = self.asleep;
	if (!wake) {
		if (self.rom == nil)
			return NO;
		CGSize size = self.screenSize;
		if (size.width == 0)
			size = CGSizeMake(floor(screen.width), floor(screen.height));
		[self set:@"Inserted" to:@[]];
		// Files may come and go while it sleeps
		NSArray *cds = [self.usedDisks filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(NSString *d, NSDictionary *) { return is_cd(d); }]];
		[self set:@"Last" to:@{@"ROM": self.rom, @"Disks": self.usedDisks, @"CDs": cds, @"Screen": NSStringFromCGSize(size)}];
	}
	NSString *rom = _settings[@"Last"][@"ROM"];
	const CGSize size = CGSizeFromString(_settings[@"Last"][@"Screen"] ?: @"");

	NSMutableString *prefs = [NSMutableString stringWithFormat:@"rom %@\n", path_of(rom)];
	BOOL cd = NO;
	for (NSString *d in _settings[@"Last"][@"Disks"]) {
		const BOOL is_one = [_settings[@"Last"][@"CDs"] containsObject:d];
		cd |= is_one;
		[prefs appendFormat:@"%@ %@\n", is_one ? @"cdrom" : @"disk", path_of(d)];
	}
	[prefs appendFormat:@"nocdrom %s\n", cd ? "false" : "true"];
	[prefs appendFormat:@"extfs %@\n", path_of(@"Shared")];
	[prefs appendFormat:@"ramsize %d\n", self.memory * 1024 * 1024];
	[prefs appendFormat:@"screen win/%d/%d\n", (int)size.width, (int)size.height];
	[prefs appendString:@"modelid 14\ncpu 4\nfpu true\ndisplaycolordepth 8\nseriala midi\nserialb midi\nether slirp\nwebproxy true\n"];
	NSURL *file = [_folder URLByAppendingPathComponent:@"prefs"];
	if (![prefs writeToURL:file atomically:YES encoding:NSUTF8StringEncoding error:nil])
		return NO;

	AVAudioSession *session = AVAudioSession.sharedInstance;
	[session setCategory:AVAudioSessionCategoryPlayback withOptions:AVAudioSessionCategoryOptionMixWithOthers error:nil];
	[session setActive:YES error:nil];
	NSURL *sleep = [_folder URLByAppendingPathComponent:@"Sleep" isDirectory:YES];
	[NSFileManager.defaultManager createDirectoryAtURL:sleep withIntermediateDirectories:YES attributes:nil error:nil];
	[sleep setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
	running = self;
	ProxyStart(self.memory);
	CoreStart(file.path.fileSystemRepresentation, self.sleepPath.fileSystemRepresentation, wake);
	return YES;
}

+ (void)ended { running = nil; }


/*
 *  MIDI connections, in the same form as Beige Box for the Mac keeps them
 */

static NSString *const MIDI_KEYS[2][2] = {
	{@"Modem Plays To", @"Modem Listens To"},
	{@"Printer Plays To", @"Printer Listens To"}
};

- (void)loadMIDIConnections
{
	NSDictionary *all = [NSDictionary dictionaryWithContentsOfURL:[_folder URLByAppendingPathComponent:@"midi.plist"]];
	for (int port = 0; port < 2; port++)
		for (int d = 0; d < 2; d++)
			for (NSDictionary *c in all[MIDI_KEYS[port][d]])
				MIDIBridgeConnect(MIDIPortBridge[port], d, [c[@"ID"] intValue], [c[@"Name"] UTF8String], true);
}

- (void)saveMIDIConnections
{
	NSMutableDictionary *all = [NSMutableDictionary dictionary];
	for (int port = 0; port < 2; port++)
		for (int d = 0; d < 2; d++) {
			NSMutableArray *list = [NSMutableArray array];
			for (const MIDIHostPort &p : MIDIBridgeHostPorts(MIDIPortBridge[port], d))
				if (p.connected)
					[list addObject:@{@"ID": @(p.id), @"Name": @(p.name.c_str())}];
			all[MIDI_KEYS[port][d]] = list;
		}
	if (![all writeToURL:[_folder URLByAppendingPathComponent:@"midi.plist"] error:nil])
		ShowAlert(@"Could not save the MIDI connections", @"They work until the old Mac shuts down.");
}

@end
