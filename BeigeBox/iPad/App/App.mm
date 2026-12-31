/*
 *  App.mm - Beige Box for iPad: app, window and menus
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
#include "midi_monitor.h"

static __weak UIWindow *main_window;

UIViewController *TopViewController(void)
{
	UIViewController *c = main_window.rootViewController;
	while (c.presentedViewController && !c.presentedViewController.isBeingDismissed)
		c = c.presentedViewController;
	return c;
}

void ShowAlert(NSString *title, NSString *message)
{
	UIAlertController *a = [UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
	[a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
	[TopViewController() presentViewController:a animated:YES completion:nil];
}


/*
 *  From the old Mac
 */

void AppWarning(const char *text)
{
	NSString *s = @(text);
	dispatch_async(dispatch_get_main_queue(), ^{ ShowAlert(@"Beige Box", s); });
}

void AppMIDIReady(void)
{
	dispatch_async(dispatch_get_main_queue(), ^{ [Machine.running loadMIDIConnections]; });
}

static void show_launcher(void)
{
	UINavigationController *n = [[UINavigationController alloc] initWithRootViewController:[LauncherViewController new]];
	[main_window.rootViewController dismissViewControllerAnimated:NO completion:nil];
	main_window.rootViewController = n;
}

void StartMachine(Machine *m)
{
	if (Machine.running)
		return;
	Machine *other = m.sleeperWithSameDisk;
	if (other && !m.asleep) {
		ShowAlert([NSString stringWithFormat:@"“%@” is asleep and has the same disk", other.name],
			@"It would lose what it was doing. Wake it up and shut it down first, or choose another disk in the settings.");
		return;
	}
	// The old Mac's screen lies on its side, below our bar, and fills the iPad
	const CGSize s = main_window.windowScene.screen.bounds.size;
	if (![m start:CGSizeMake(MAX(s.width, s.height), MIN(s.width, s.height) - HEADER_HEIGHT)]) {
		ShowAlert(@"The old Mac could not start", @"Beige Box could not save its settings. Is the iPad full?");
		return;
	}
	main_window.rootViewController = [ScreenViewController new];
}

static void did_not_wake(Machine *m, NSString *why)
{
	UIAlertController *a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"“%@” could not wake up", m.name]
		message:[why stringByAppendingString:@" You can start it up instead. What you hadn't saved in its programs is lost then."]
		preferredStyle:UIAlertControllerStyleAlert];
	[a addAction:[UIAlertAction actionWithTitle:@"Leave It Asleep" style:UIAlertActionStyleCancel handler:nil]];
	[a addAction:[UIAlertAction actionWithTitle:@"Start Up" style:UIAlertActionStyleDestructive handler:^(UIAlertAction *) {
		[m forgetSleep];
		StartMachine(m);
	}]];
	[TopViewController() presentViewController:a animated:YES completion:nil];
}

void AppSleepFailed(const char *error)
{
	NSString *s = @(error);
	dispatch_async(dispatch_get_main_queue(), ^{
		if ([main_window.rootViewController isKindOfClass:ScreenViewController.class])
			[(ScreenViewController *)main_window.rootViewController sleepFailed:s];
	});
}

void AppMacEnded(CoreEnd how, const char *error)
{
	NSString *s = error ? @(error) : nil;
	dispatch_async(dispatch_get_main_queue(), ^{
		UIApplication.sharedApplication.idleTimerDisabled = NO;
		Machine *m = Machine.running;
		[Machine ended];
		if (how == CORE_SHUT_DOWN || how == CORE_FAILED)
			m.picture = nil;
		show_launcher();
		if (how == CORE_FAILED)
			ShowAlert(@"The old Mac could not go on", s);
		else if (how == CORE_DID_NOT_WAKE)
			did_not_wake(m, s);
	});
}


/*
 *  App
 */

@interface AppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation AppDelegate

- (BOOL)application:(UIApplication *)app didFinishLaunchingWithOptions:(NSDictionary *)options
{
	NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
	[center addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
		if ([n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue] == AVAudioSessionInterruptionTypeEnded) {
			[AVAudioSession.sharedInstance setActive:YES error:nil];
			CoreSoundResume();
		}
	}];
	return YES;
}

// Swiping the app away is fine, too
- (void)applicationWillTerminate:(UIApplication *)app
{
	MIDIPanic();
	CoreSleepAndWait(4);
}

// The iPad's menu bar gets one menu. The standard ones go, because their shortcuts
// (Command-C, Command-W, Command-Q...) belong to the old Mac
- (void)buildMenuWithBuilder:(id<UIMenuBuilder>)builder
{
	[super buildMenuWithBuilder:builder];
	if (builder.system != UIMenuSystem.mainSystem)
		return;
	for (UIMenuIdentifier i in @[UIMenuFile, UIMenuEdit, UIMenuFormat, UIMenuView, UIMenuWindow, UIMenuHelp, UIMenuServices, UIMenuHide, UIMenuQuit, UIMenuPreferences])
		[builder removeMenuForIdentifier:i];
	UIMenu *menu = [UIMenu menuWithTitle:@"Old Mac" children:@[
		[UICommand commandWithTitle:@"On-Screen Keyboard" image:nil action:@selector(toggleKeyboard) propertyList:nil],
		[UICommand commandWithTitle:@"Touch Works Like a Trackpad" image:nil action:@selector(toggleTrackpad) propertyList:nil],
		[UICommand commandWithTitle:@"Send Command-Q" image:nil action:@selector(sendQuit) propertyList:nil],
		[UICommand commandWithTitle:@"MIDI Connections…" image:nil action:@selector(showMIDI) propertyList:nil],
		[UICommand commandWithTitle:@"Stop All MIDI Notes" image:nil action:@selector(stopNotes) propertyList:nil],
		[UICommand commandWithTitle:@"Sleep" image:nil action:@selector(putToSleep) propertyList:nil],
		[UICommand commandWithTitle:@"Shut Down…" image:nil action:@selector(shutDown) propertyList:nil],
		[UICommand commandWithTitle:@"Turn Off…" image:nil action:@selector(turnOff) propertyList:nil],
	]];
	[builder insertSiblingMenu:menu afterMenuForIdentifier:UIMenuApplication];
}

@end


@interface SceneDelegate : UIResponder <UIWindowSceneDelegate>
@property (strong, nonatomic) UIWindow *window;
@end

@implementation SceneDelegate {
	NSTimer *_remember;
}

- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options
{
	self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
	main_window = self.window;
	if (Machine.running)				// iPadOS closed the window, but not the app
		main_window.rootViewController = [ScreenViewController new];
	else
		show_launcher();
	[self.window makeKeyAndVisible];
#ifdef BEIGEBOX_SPEED_TEST
	if (getenv("BEIGEBOX_START_UP"))	// To start it up many times
		dispatch_async(dispatch_get_main_queue(), ^{ StartMachine(Machine.all.firstObject); });
#endif
}

- (void)sceneDidEnterBackground:(UIScene *)scene
{
	// iPadOS may end the app later without a word
	CoreSavePRAM();
	CoreRemember();
	if ([self.window.rootViewController isKindOfClass:ScreenViewController.class])
		[(ScreenViewController *)self.window.rootViewController keepPicture];
	[_remember invalidate];
	_remember = [NSTimer scheduledTimerWithTimeInterval:20 repeats:YES block:^(NSTimer *) {
		if (Machine.running)
			CoreRememberAgain();
	}];
}

- (void)sceneWillEnterForeground:(UIScene *)scene
{
	[_remember invalidate];
	_remember = nil;
}

- (void)sceneDidBecomeActive:(UIScene *)scene
{
	if (Machine.running == nil)
		return;
	CoreSoundResume();					// Not every interruption says when it's over
	ProxyCheck();						// iPadOS takes sockets away from an app that was asleep
}

@end

int main(int argc, char *argv[])
{
	@autoreleasepool {
		return UIApplicationMain(argc, argv, nil, NSStringFromClass(AppDelegate.class));
	}
}
