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
#include <sys/stat.h>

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

// Whether it may have a System Folder. A plain image of a disk says where it is; with partitions we don't know
static BOOL can_start_up(NSString *name)
{
	const off_t folder = file_has(name, "BD", 2, 0x400) ? 0x45c : file_has(name, "H+", 2, 0x400) ? 0x450 : 0;
	return folder == 0 || !file_has(name, "\0\0\0", 4, folder);
}

static BOOL is_dmg(NSString *ext) { return [ext isEqualToString:@"dmg"]; }

static Machine *running;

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

// Files that aren't in the folder yet have their whole path
static NSString *path_of(NSString *name)
{
	return name.absolutePath ? name : [documents() URLByAppendingPathComponent:name].path;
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
	m->_settings = [@{@"Name": name, @"Created": NSDate.date} mutableCopy];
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

static const unsigned long long POWERPC_ROM_SIZE = 4 * 1024 * 1024;

static BOOL has_disk_name(NSString *ext, unsigned long long size)
{
	return is_dmg(ext) || (size >= 400 * 1024 && [extensions(@"dsk img image hda hfv hfs raw iso toast cdr bin") containsObject:ext]);
}

static BOOL is_disk(NSString *name)
{
	NSString *ext = name.pathExtension.lowercaseString;
	return has_disk_name(ext, [Machine sizeOfDisk:name]) && (![ext isEqualToString:@"bin"] || is_bin_disk(name));
}

+ (NSArray<NSString *> *)roms
{
	auto roms = [](BOOL powerpc) {
		return files_with(^BOOL(NSString *ext, unsigned long long size) {
			const BOOL fits = powerpc ? size == POWERPC_ROM_SIZE : size == 512 * 1024 || size == 1024 * 1024;
			return fits ? [extensions(@"rom bin") containsObject:ext] || ext.length == 0 : NO;
		});
	};
	// 68K ones first: old Macs from before there were Power Macs may have none chosen
	return [roms(NO) arrayByAddingObjectsFromArray:roms(YES)];
}

+ (BOOL)isPowerPCROM:(NSString *)name { return [self sizeOfDisk:name] == POWERPC_ROM_SIZE; }

- (BOOL)powerPC
{
	if (self == running || self.asleep)
		return [_settings[@"Last"][@"PowerPC"] boolValue];
	NSString *rom = self.rom;
	return rom != nil && [Machine isPowerPCROM:rom];
}

- (NSArray<NSString *> *)disks
{
	NSArray *roms = Machine.roms;
	NSArray *found = files_with(^BOOL(NSString *ext, unsigned long long size) { return has_disk_name(ext, size); });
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

// Without a choice it's the first one that isn't a CD and has a System Folder
- (NSString *)startupDisk
{
	NSString *chosen = _settings[@"StartupDisk"], *first = nil;
	for (NSString *d in self.usedDisks) {
		if ([d isEqualToString:chosen])
			return d;
		if (first == nil && !is_cd(d) && can_start_up(d))
			first = d;
	}
	return first;
}

+ (NSArray<NSString *> *)disksElsewhere
{
	NSMutableArray *found = [NSMutableArray array];
	NSDirectoryEnumerator<NSString *> *files = [NSFileManager.defaultManager enumeratorAtPath:documents().path];
	int count = 0;
	for (NSString *name in files) {
		NSString *last = name.lastPathComponent;
		if (++count > 20000)				// Somebody's whole archive
			break;
		if ([files.fileAttributes.fileType isEqualToString:NSFileTypeDirectory]) {
			if ([last hasPrefix:@"."] || [name isEqualToString:@"Shared/Trash"] || [last.pathExtension isEqualToString:@"sparsebundle"])
				[files skipDescendants];
		} else if (files.level > 1 && ![last hasPrefix:@"."] && is_disk(name))
			[found addObject:name];
	}
	return [found sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
}

+ (NSURL *)urlOfDisk:(NSString *)name { return [NSURL fileURLWithPath:path_of(name)]; }

- (NSString *)rom
{
	NSArray *roms = Machine.roms;
	NSString *chosen = _settings[@"ROM"];
	return chosen && [roms containsObject:chosen] ? chosen : roms.firstObject;
}

- (void)setRom:(NSString *)name
{
	const BOOL before = self.powerPC;
	_settings[@"ROM"] = name;
	if (self.powerPC != before)
		[_settings removeObjectForKey:@"Memory"];	// Another kind of Mac needs another size
	[self save];
}

- (NSArray<NSNumber *> *)memorySizes { return self.powerPC ? @[@64, @128, @256, @512] : @[@14, @32, @64, @128]; }

- (int)memory
{
	const int mb = [_settings[@"Memory"] intValue];
	NSArray<NSNumber *> *sizes = self.memorySizes;
	if (mb >= sizes.firstObject.intValue && mb <= sizes.lastObject.intValue)
		return mb;
	return self.powerPC ? 512 : 32;			// With 128, Mac OS 8.6 can't load TCP/IP once MacSurf runs
}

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

static BOOL same_file(const struct stat &a, const struct stat &b) { return a.st_dev == b.st_dev && a.st_ino == b.st_ino; }

+ (BOOL)disk:(NSString *)name isAt:(NSString *)path
{
	struct stat a, b;
	return stat(path_of(name).fileSystemRepresentation, &a) == 0 && stat(path.fileSystemRepresentation, &b) == 0 && same_file(a, b);
}

// The old Mac may have a disk in a drive that isn't on its desktop. It has the file open then
static BOOL is_open(NSString *name)
{
	struct stat file, st;
	if (stat(path_of(name).fileSystemRepresentation, &file))
		return NO;
	for (int fd = getdtablesize() - 1; fd >= 0; fd--)
		if (fstat(fd, &st) == 0 && same_file(st, file))
			return YES;
	return NO;
}

+ (NSString *)whyDiskIsBusy:(NSString *)name
{
	if (running) {
		for (const CoreDisk &d : CoreDisks())
			if ([self disk:name isAt:@(d.path.c_str())])
				return [NSString stringWithFormat:d.can_eject ? @"“%@” is using it. Eject it first." :
					@"“%@” started up from it. Shut it down first.", running.name];
		if (is_open(name))
			return [NSString stringWithFormat:@"“%@” is using it. Shut it down first.", running.name];
	}
	for (Machine *m in Machine.all)
		if (m.asleep)
			for (const std::string &d : CoreSleepingDisks(m.sleepPath.fileSystemRepresentation))
				if ([self disk:name isAt:path_of(@(d.c_str()))])
					return [NSString stringWithFormat:@"“%@” is asleep and uses it. Wake it up and shut it down first.", m.name];
	return nil;
}

+ (NSString *)deleteDisk:(NSString *)name
{
	NSString *why = [self whyDiskIsBusy:name];
	NSError *error = nil;
	if (why)
		return why;
	if (![NSFileManager.defaultManager removeItemAtPath:path_of(name) error:&error])
		return error.localizedDescription;
	for (Machine *m in Machine.all) {		// Another one may get this name
		[m setDisk:name used:YES];
		if ([m->_settings[@"StartupDisk"] isEqualToString:name]) {
			[m->_settings removeObjectForKey:@"StartupDisk"];
			[m save];
		}
	}
	return nil;
}

+ (NSString *)whyDiskCantGrow:(NSString *)name to:(unsigned long long)size
{
	NSString *busy = [self whyDiskIsBusy:name];
	if (busy)
		return busy;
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

// The name of a new file, never of one that's there: it may be a disk with somebody's work on it
static NSURL *new_file(NSString *name)
{
	NSString *base = name.stringByDeletingPathExtension, *ext = name.pathExtension;
	NSURL *to = [documents() URLByAppendingPathComponent:name];
	for (int i = 2; [NSFileManager.defaultManager fileExistsAtPath:to.path]; i++) {
		NSString *other = [NSString stringWithFormat:@"%@ %d", base, i];
		to = [documents() URLByAppendingPathComponent:ext.length ? [other stringByAppendingPathExtension:ext] : other];
	}
	return to;
}

// Returns a message for the user if something went wrong. 'name' is nil if the file isn't there then
static NSString *add_file(NSURL *url, BOOL disk, BOOL move, NSString **name)
{
	NSFileManager *fm = NSFileManager.defaultManager;
	NSString *last = url.lastPathComponent;
	if ([Machine disk:last isAt:url.path]) {	// It was chosen in our own folder
		*name = last;
		return !disk || is_disk(last) ? nil : @"This isn't a disk image Beige Box can use.";
	}
	NSString *part = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
	__block NSString *problem = nil;
	__block NSURL *to = nil;
	NSError *coordination = nil;		// Files in iCloud are downloaded first
	[[NSFileCoordinator new] coordinateReadingItemAtURL:url options:0 error:&coordination byAccessor:^(NSURL *from) {
		NSError *e = nil;
		if (disk && !is_disk(from.path))
			problem = @"This isn't a disk image Beige Box can use. It takes .img, .dsk, .iso, .toast and similar files. "
				"Take images out of archives first.";
		// Under another name until it's complete, so that no old Mac gets half a disk
		else if (![fm copyItemAtPath:from.path toPath:part error:&e])
			problem = e.localizedDescription;
		else if ([Machine sizeOfDisk:part] != [Machine sizeOfDisk:from.path])
			problem = @"The copy isn't complete.";
		else {	// Images from a locked folder or a download may be read-only
			[fm setAttributes:@{NSFilePosixPermissions: @0644} ofItemAtPath:part error:nil];
			to = new_file(last);
			if (![fm moveItemAtPath:part toPath:to.path error:&e]) {
				problem = e.localizedDescription;
				to = nil;
			}
		}
	}];
	unlink(part.fileSystemRepresentation);
	*name = to.lastPathComponent;
	if (to == nil)
		return problem ?: coordination.localizedDescription ?: @"The file could not be read.";
	if (!move)
		return nil;
	__block NSError *error = nil;
	coordination = nil;
	[[NSFileCoordinator new] coordinateWritingItemAtURL:url options:NSFileCoordinatorWritingForDeleting error:&coordination byAccessor:^(NSURL *old) {
		NSError *e = nil;
		if (![fm removeItemAtURL:old error:&e])
			error = e;
	}];
	return coordination || error ? @"It was copied, but the original could not be deleted. It's still where it was." : nil;
}

+ (void)add:(NSURL *)url disk:(BOOL)disk move:(BOOL)move done:(void (^)(NSString *, NSString *))done
{
	static dispatch_queue_t queue = dispatch_queue_create("Files", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
	UIApplication *app = UIApplication.sharedApplication;
	__block UIBackgroundTaskIdentifier task = [app beginBackgroundTaskWithName:@"New disk" expirationHandler:^{
		[app endBackgroundTask:task];
		task = UIBackgroundTaskInvalid;
	}];
	dispatch_async(queue, ^{
		const BOOL scoped = [url startAccessingSecurityScopedResource];
		NSString *name = nil;
		NSString *problem = add_file(url, disk, move, &name);
		if (scoped)
			[url stopAccessingSecurityScopedResource];
		dispatch_async(dispatch_get_main_queue(), ^{
			if (task != UIBackgroundTaskInvalid)
				[app endBackgroundTask:task];
			done(name, problem);
		});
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
		[self set:@"ROM" to:self.rom];		// Or it could be another kind of Mac once there are more ROMs
		// Files may come and go while it sleeps
		NSArray *cds = [self.usedDisks filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(NSString *d, NSDictionary *) { return is_cd(d); }]];
		[self set:@"Last" to:@{@"ROM": self.rom, @"PowerPC": @([Machine isPowerPCROM:self.rom]), @"Disks": self.usedDisks, @"CDs": cds, @"Screen": NSStringFromCGSize(size)}];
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
	EngineUse(self.powerPC);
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
				MIDIBridgeConnect(CoreMIDIPort(port), d, [c[@"ID"] intValue], [c[@"Name"] UTF8String], true);
}

- (void)saveMIDIConnections
{
	NSMutableDictionary *all = [NSMutableDictionary dictionary];
	for (int port = 0; port < 2; port++)
		for (int d = 0; d < 2; d++) {
			NSMutableArray *list = [NSMutableArray array];
			for (const MIDIHostPort &p : MIDIBridgeHostPorts(CoreMIDIPort(port), d))
				if (p.connected)
					[list addObject:@{@"ID": @(p.id), @"Name": @(p.name.c_str())}];
			all[MIDI_KEYS[port][d]] = list;
		}
	if (![all writeToURL:[_folder URLByAppendingPathComponent:@"midi.plist"] error:nil])
		ShowAlert(@"Could not save the MIDI connections", @"They work until the old Mac shuts down.");
}

@end
