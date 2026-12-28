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

// What the old Mac is made of. ROMs and disk images are files in the app's Documents folder,
// which the Files app shows, too
@interface Machine : NSObject
@property (class, readonly) Machine *shared;
@property (readonly) NSURL *documents;
@property (readonly) NSArray<NSString *> *roms;		// File names
@property (readonly) NSArray<NSString *> *disks;	// The one it starts up from is first
@property NSString *rom;							// nil if there's none
@property int memory;								// MB
@property CGSize screenSize;						// Zero = fill the iPad
- (BOOL)usesDisk:(NSString *)name;
- (void)setDisk:(NSString *)name used:(BOOL)used;
- (void)startUpFrom:(NSString *)name;
- (void)add:(NSURL *)url done:(void (^)(NSError *error))done;	// Copies the file; done in the main thread
- (BOOL)start:(CGSize)ipad;							// Returns NO if there's no ROM

// Connections to other MIDI ports, which are kept next to the machine's settings
- (void)loadMIDIConnections;
- (void)saveMIDIConnections;
@end

@interface StartViewController : UITableViewController
@end

@interface ScreenViewController : UIViewController
- (void)showMIDI;
- (void)toggleTrackpad;
- (void)toggleKeyboard;
- (void)shutDown;
- (void)turnOff;
@end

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
