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
	dispatch_async(dispatch_get_main_queue(), ^{ [Machine.shared loadMIDIConnections]; });
}

void AppMacEnded(const char *error)
{
	NSString *s = error ? @(error) : @"It is now safe to close Beige Box. To use the old Mac again, open the app again.";
	NSString *title = error ? @"The old Mac could not go on" : @"The old Mac is shut down";
	dispatch_async(dispatch_get_main_queue(), ^{
		UIApplication.sharedApplication.idleTimerDisabled = NO;
		// It can't start twice in one go, so the app has to end, too
		UIAlertController *a = [UIAlertController alertControllerWithTitle:title message:s preferredStyle:UIAlertControllerStyleAlert];
		[a addAction:[UIAlertAction actionWithTitle:@"Close Beige Box" style:UIAlertActionStyleDefault handler:^(UIAlertAction *) { exit(0); }]];
		UIViewController *root = main_window.rootViewController;
		void (^show)(void) = ^{ [root presentViewController:a animated:YES completion:nil]; };
		if (root.presentedViewController)
			[root dismissViewControllerAnimated:NO completion:show];
		else
			show();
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
		[UICommand commandWithTitle:@"MIDI Connections…" image:nil action:@selector(showMIDI) propertyList:nil],
		[UICommand commandWithTitle:@"Stop All MIDI Notes" image:nil action:@selector(stopNotes) propertyList:nil],
		[UICommand commandWithTitle:@"Shut Down…" image:nil action:@selector(shutDown) propertyList:nil],
		[UICommand commandWithTitle:@"Turn Off…" image:nil action:@selector(turnOff) propertyList:nil],
	]];
	[builder insertSiblingMenu:menu afterMenuForIdentifier:UIMenuApplication];
}

@end


@interface SceneDelegate : UIResponder <UIWindowSceneDelegate>
@property (strong, nonatomic) UIWindow *window;
@end

@implementation SceneDelegate

- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options
{
	self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
	main_window = self.window;
	self.window.rootViewController = [[UINavigationController alloc] initWithRootViewController:[StartViewController new]];
	[self.window makeKeyAndVisible];
}

- (void)sceneDidEnterBackground:(UIScene *)scene
{
	CoreSavePRAM();		// iPadOS may end the app later without a word
}

@end

int main(int argc, char *argv[])
{
	@autoreleasepool {
		return UIApplicationMain(argc, argv, nil, NSStringFromClass(AppDelegate.class));
	}
}
