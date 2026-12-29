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
#include "ios_core.h"
#include "midi_coremidi.h"

static NSSet *extensions(NSString *s) { return [NSSet setWithArray:[s componentsSeparatedByString:@" "]]; }

@implementation Machine {
	NSUserDefaults *_defaults;
	NSURL *_folder;
}

+ (Machine *)shared
{
	static Machine *m = [Machine new];
	return m;
}

- (instancetype)init
{
	self = [super init];
	NSFileManager *fm = NSFileManager.defaultManager;
	_defaults = NSUserDefaults.standardUserDefaults;
	[_defaults registerDefaults:@{@"Memory": @32}];
	_documents = [fm URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
	NSURL *support = [fm URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
	_folder = [support URLByAppendingPathComponent:@"Machine"];
	[fm createDirectoryAtURL:_folder withIntermediateDirectories:YES attributes:nil error:nil];
	[fm createDirectoryAtURL:[_documents URLByAppendingPathComponent:@"Shared"] withIntermediateDirectories:YES attributes:nil error:nil];
	return self;
}

- (NSString *)path:(NSString *)name
{
	return [_documents URLByAppendingPathComponent:name].path;
}


/*
 *  Files
 */

- (NSArray<NSString *> *)filesWith:(BOOL (^)(NSString *ext, unsigned long long size))test
{
	NSMutableArray *found = [NSMutableArray array];
	NSFileManager *fm = NSFileManager.defaultManager;
	for (NSString *name in [fm contentsOfDirectoryAtPath:_documents.path error:nil]) {
		NSDictionary *a = [fm attributesOfItemAtPath:[self path:name] error:nil];
		if (![name hasPrefix:@"."] && [a.fileType isEqualToString:NSFileTypeRegular] && test(name.pathExtension.lowercaseString, a.fileSize))
			[found addObject:name];
	}
	return [found sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
}

- (NSArray<NSString *> *)roms
{
	return [self filesWith:^BOOL(NSString *ext, unsigned long long size) {
		return size == 512 * 1024 || size == 1024 * 1024 ? [extensions(@"rom bin") containsObject:ext] || ext.length == 0 : NO;
	}];
}

- (NSArray<NSString *> *)disks
{
	NSArray *roms = self.roms;
	NSArray *found = [self filesWith:^BOOL(NSString *ext, unsigned long long size) {
		return size >= 400 * 1024 && [extensions(@"dsk img image hda hfv hfs raw iso toast cdr") containsObject:ext];
	}];
	NSString *first = [_defaults stringForKey:@"StartupDisk"];
	NSMutableArray *disks = [NSMutableArray array];
	for (NSString *d in found)
		if (![roms containsObject:d])
			[disks insertObject:d atIndex:[d isEqualToString:first] ? 0 : disks.count];
	return disks;
}

- (NSString *)rom
{
	NSArray *roms = self.roms;
	NSString *chosen = [_defaults stringForKey:@"ROM"];
	return chosen && [roms containsObject:chosen] ? chosen : roms.firstObject;
}

- (void)setRom:(NSString *)name { [_defaults setObject:name forKey:@"ROM"]; }
- (int)memory { return (int)[_defaults integerForKey:@"Memory"]; }
- (void)setMemory:(int)mb { [_defaults setInteger:mb forKey:@"Memory"]; }
- (CGSize)screenSize { return CGSizeFromString([_defaults stringForKey:@"Screen"] ?: @""); }
- (void)setScreenSize:(CGSize)size { [_defaults setObject:NSStringFromCGSize(size) forKey:@"Screen"]; }

- (BOOL)usesDisk:(NSString *)name
{
	return ![[_defaults stringArrayForKey:@"UnusedDisks"] containsObject:name];
}

- (void)setDisk:(NSString *)name used:(BOOL)used
{
	NSMutableSet *unused = [NSMutableSet setWithArray:[_defaults stringArrayForKey:@"UnusedDisks"] ?: @[]];
	used ? [unused removeObject:name] : [unused addObject:name];
	[_defaults setObject:unused.allObjects forKey:@"UnusedDisks"];
}

- (void)startUpFrom:(NSString *)name
{
	[_defaults setObject:name forKey:@"StartupDisk"];
	[self setDisk:name used:YES];
}

- (void)add:(NSURL *)url done:(void (^)(NSError *))done
{
	NSURL *documents = _documents;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		const BOOL scoped = [url startAccessingSecurityScopedResource];
		NSFileManager *fm = NSFileManager.defaultManager;
		// Never over a file that's there: it may be a disk with somebody's work on it
		NSString *base = url.lastPathComponent.stringByDeletingPathExtension, *ext = url.pathExtension;
		NSURL *to = [documents URLByAppendingPathComponent:url.lastPathComponent];
		for (int i = 2; [fm fileExistsAtPath:to.path]; i++) {
			NSString *name = [NSString stringWithFormat:@"%@ %d", base, i];
			to = [documents URLByAppendingPathComponent:ext.length ? [name stringByAppendingPathExtension:ext] : name];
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
		dispatch_async(dispatch_get_main_queue(), ^{ done(result); });
	});
}


/*
 *  Start
 */

- (BOOL)start:(CGSize)ipad
{
	NSString *rom = self.rom;
	if (rom == nil)
		return NO;
	CGSize size = self.screenSize;
	if (size.width == 0)
		size = CGSizeMake((int)MAX(ipad.width, ipad.height) & ~15, (int)MIN(ipad.width, ipad.height));

	NSMutableString *prefs = [NSMutableString stringWithFormat:@"rom %@\n", [self path:rom]];
	BOOL cd = NO;
	for (NSString *d in self.disks) {
		if (![self usesDisk:d])
			continue;
		const BOOL is_cd = [extensions(@"iso toast cdr") containsObject:d.pathExtension.lowercaseString];
		if (is_cd && cd)
			continue;		// It has one CD-ROM drive
		cd |= is_cd;
		[prefs appendFormat:@"%@ %@\n", is_cd ? @"cdrom" : @"disk", [self path:d]];
	}
	[prefs appendFormat:@"nocdrom %s\n", cd ? "false" : "true"];
	[prefs appendFormat:@"extfs %@\n", [self path:@"Shared"]];
	[prefs appendFormat:@"ramsize %d\n", self.memory * 1024 * 1024];
	[prefs appendFormat:@"screen win/%d/%d\n", (int)size.width, (int)size.height];
	[prefs appendString:@"modelid 14\ncpu 4\nfpu true\ndisplaycolordepth 8\nseriala midi\nserialb midi\nether slirp\nwebproxy false\n"];
	NSURL *file = [_folder URLByAppendingPathComponent:@"prefs"];
	if (![prefs writeToURL:file atomically:YES encoding:NSUTF8StringEncoding error:nil])
		return NO;

	AVAudioSession *session = AVAudioSession.sharedInstance;
	[session setCategory:AVAudioSessionCategoryPlayback withOptions:AVAudioSessionCategoryOptionMixWithOthers error:nil];
	[session setActive:YES error:nil];
	CoreStart(file.path.fileSystemRepresentation);
	return YES;
}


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
