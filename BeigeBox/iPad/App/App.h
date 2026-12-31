/*
 *  App.h - Beige Box for iPad: the parts of the app
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#import <UIKit/UIKit.h>

// What an old Mac is made of. ROMs and disk images are files in the app's Documents folder,
// which the Files app shows, too. All machines can use them. The rest is in a folder for each
@interface Machine : NSObject
@property (class, readonly) NSArray<Machine *> *all;	// There's always one
@property (class, readonly) Machine *running;			// or nil
@property (class, readonly) NSArray<NSString *> *roms;	// File names
+ (Machine *)make;
// Copies or moves a file into the folder. done comes in the main thread, with the file's name there,
// and a message for the user if something went wrong
+ (void)add:(NSURL *)url disk:(BOOL)disk move:(BOOL)move done:(void (^)(NSString *name, NSString *problem))done;
- (void)remove;										// Not its disks

@property NSString *name;
@property (readonly) NSArray<NSString *> *disks;	// All there are. The one it starts up from is first
@property NSString *rom;							// nil if there's none. It decides which kind of Mac this is
@property (readonly) BOOL powerPC;					// A Power Mac, and not a 68K one
+ (BOOL)isPowerPCROM:(NSString *)name;
@property (readonly) NSArray<NSNumber *> *memorySizes;
@property int memory;								// MB
@property CGSize screenSize;						// Zero = fill the iPad
@property (readonly) NSString *startupDisk;			// nil if it has none
- (BOOL)usesDisk:(NSString *)name;					// When it starts up
- (void)setDisk:(NSString *)name used:(BOOL)used;
- (void)startUpFrom:(NSString *)name;
+ (unsigned long long)sizeOfDisk:(NSString *)name;
+ (NSArray<NSString *> *)disksElsewhere;			// In folders in the app's folder, such as "Shared/Games.img"
+ (NSURL *)urlOfDisk:(NSString *)name;
+ (NSString *)whyDiskIsBusy:(NSString *)name;		// It can't be moved, replaced or deleted then. Otherwise nil
+ (NSString *)deleteDisk:(NSString *)name;			// For good. Returns an error or nil
+ (NSArray<NSNumber *> *)largerSizesForDisk:(NSString *)name;	// MB. None if it can't be made larger
// Replaces the disk with a larger one with the same files. progress and done come in the main thread;
// progress returns NO to stop, and then done gets an empty string. Otherwise it gets an error or nil
+ (void)growDisk:(NSString *)name to:(int)mb progress:(BOOL (^)(double))progress done:(void (^)(NSString *error))done;

@property (readonly) BOOL asleep;					// Its settings can't change then
@property UIImage *picture;							// Of its screen, when it went to sleep
- (Machine *)sleeperWithSameDisk;					// Another one, which would lose its memory

// While it runs
@property (readonly) NSArray<NSString *> *disksToInsert;
- (void)insertDisk:(NSString *)name;
+ (BOOL)disk:(NSString *)name isAt:(NSString *)path;
+ (BOOL)isCD:(NSString *)name;
- (BOOL)start:(CGSize)screen;						// Or wake it up. Returns NO if it couldn't save its settings
- (void)forgetSleep;
+ (void)ended;

// Connections to other MIDI ports, which are kept next to the machine's settings
- (void)loadMIDIConnections;
- (void)saveMIDIConnections;
@end

@interface LauncherViewController : UICollectionViewController
@end

@interface SettingsViewController : UITableViewController
- (instancetype)initWithMachine:(Machine *)machine;
@end

// The disk images there are, and which of them an old Mac has when it starts up
@interface DisksViewController : UITableViewController
- (instancetype)initWithMachine:(Machine *)machine;
@end

extern void StartMachine(Machine *machine);
extern void EngineUse(BOOL powerpc);		// Before CoreStart()
extern "C" void ProxyCheck(void);			// Start it again if it has ended
extern "C" void ProxyStart(int memory);	// The web proxy for the old Mac's browsers, in ../Proxy. MB of the old Mac

@interface ScreenViewController : UIViewController
- (void)showMIDI;
- (void)toggleTrackpad;
- (void)toggleKeyboard;
- (void)sendQuit;
- (void)putToSleep;
- (void)shutDown;
- (void)turnOff;
- (void)keepPicture;
- (void)sleepFailed:(NSString *)why;
@end
extern const CGFloat HEADER_HEIGHT;		// Of the bar above the old Mac's screen

// A Mac keyboard on the iPad's screen
@interface KeyboardView : UIView
@property (copy) void (^key)(int code, BOOL down);
@property (copy) void (^hide)(void);
- (void)usedAt:(CFTimeInterval)time;	// A click counts as a key for Shift, Command... that were tapped before it
- (void)reset;				// All keys were let go
@end

@interface MIDIViewController : UITableViewController
@end

extern UIViewController *TopViewController(void);
extern void ShowAlert(NSString *title, NSString *message);
