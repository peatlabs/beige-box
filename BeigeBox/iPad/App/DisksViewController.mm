/*
 *  DisksViewController.mm - Beige Box for iPad: the disk images there are
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#import "App.h"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "ios_core.h"

enum { SECTION_ADD, SECTION_DISKS, SECTION_ELSEWHERE, SECTIONS };

@interface DisksViewController () <UIDocumentPickerDelegate>
@end

@implementation DisksViewController {
	Machine *_machine;
	NSArray<NSString *> *_disks, *_elsewhere;
	NSDictionary<NSString *, NSNumber *> *_mounted;		// Whether it can be ejected, while the old Mac runs
	NSMutableArray<NSString *> *_problems;
	int _copying;
	NSTimer *_timer;
}

- (instancetype)initWithMachine:(Machine *)machine
{
	self = [super initWithStyle:UITableViewStyleInsetGrouped];
	_machine = machine;
	_problems = [NSMutableArray array];
	return self;
}

- (void)viewDidLoad
{
	[super viewDidLoad];
	self.title = @"Disks";
	if (self.presentingViewController)
		self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone
			target:self action:@selector(done)];
	// Files may have come in through the Files app
	[NSNotificationCenter.defaultCenter addObserver:self selector:@selector(reload) name:UIApplicationDidBecomeActiveNotification object:nil];
	[self reload];
}

- (void)viewWillAppear:(BOOL)animated
{
	[super viewWillAppear:animated];
	__weak DisksViewController *weak = self;	// Disks come and go in the old Mac
	[_timer invalidate];
	_timer = [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *) { [weak look]; }];
}

- (void)viewDidDisappear:(BOOL)animated
{
	[super viewDidDisappear:animated];
	[_timer invalidate];
}

- (void)done { [self dismissViewControllerAnimated:YES completion:nil]; }

- (NSDictionary *)mounted
{
	NSMutableDictionary *mounted = [NSMutableDictionary dictionary];
	if (_machine == Machine.running)
		for (const CoreDisk &core : CoreDisks())
			for (NSArray *list in @[_disks, _elsewhere])
				for (NSString *d in list)
					if ([Machine disk:d isAt:@(core.path.c_str())])
						mounted[d] = @(core.can_eject);
	return mounted;
}

- (void)look
{
	if (![self.mounted isEqualToDictionary:_mounted])
		[self reload];
}

- (void)reload
{
	_disks = _machine.disks;
	_elsewhere = Machine.disksElsewhere;
	_mounted = self.mounted;
	[self.tableView reloadData];
}


/*
 *  What can be done with a disk
 */

static NSString *size_name(unsigned long long bytes)
{
	const double mb = bytes / 1048576.0;
	return mb >= 1000 ? [NSString stringWithFormat:@"%.2g GB", mb / 1024] : [NSString stringWithFormat:@"%.3g MB", mb];
}

- (UIAction *)item:(NSString *)title image:(NSString *)image do:(void (^)(void))block
{
	return [UIAction actionWithTitle:title image:image ? [UIImage systemImageNamed:image] : nil identifier:nil handler:^(UIAction *) { block(); }];
}

- (UIMenu *)menuForDisk:(NSString *)d
{
	__weak DisksViewController *weak = self;
	Machine *m = _machine;
	NSMutableArray *items = [NSMutableArray array];
	if (m == Machine.running && _mounted[d] == nil)
		[items addObject:[self item:@"Insert Now" image:@"arrow.down.to.line" do:^{ [m insertDisk:d]; }]];
	else if (_mounted[d].boolValue)
		[items addObject:[self item:@"Eject" image:@"eject" do:^{ CoreEjectDisk([Machine urlOfDisk:d].path.fileSystemRepresentation); }]];
	if (![d isEqualToString:m.startupDisk])
		[items addObject:[self item:@"Start Up from This Disk" image:@"power" do:^{ [m startUpFrom:d]; [weak reload]; }]];
	NSMutableArray *sizes = [NSMutableArray array];
	for (NSNumber *mb in [Machine largerSizesForDisk:d])
		[sizes addObject:[self item:size_name(mb.unsignedLongLongValue << 20) image:nil do:^{ [weak grow:d to:mb.intValue]; }]];
	if (sizes.count)
		[items addObject:[UIMenu menuWithTitle:@"Make Larger" image:[UIImage systemImageNamed:@"arrow.up.left.and.arrow.down.right"]
			identifier:nil options:0 children:sizes]];
	UIAction *remove = [self item:@"Delete…" image:@"trash" do:^{ [weak askToDelete:d]; }];
	remove.attributes = UIMenuElementAttributesDestructive;
	[items addObject:remove];
	return [UIMenu menuWithChildren:items];
}

- (void)askToDelete:(NSString *)d
{
	NSString *why = [Machine whyDiskIsBusy:d];
	if (why) {
		ShowAlert([NSString stringWithFormat:@"“%@” can't be deleted now", d], why);
		return;
	}
	NSMutableString *message = [NSMutableString string];
	for (Machine *m in Machine.all)
		if ([d isEqualToString:m.startupDisk])
			[message appendFormat:@"“%@” starts up from it. ", m.name];
	[message appendFormat:@"The disk image and everything on it (%@) will be gone for good. You can't undo this.", size_name([Machine sizeOfDisk:d])];
	UIAlertController *a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Delete “%@”?", d]
		message:message preferredStyle:UIAlertControllerStyleAlert];
	[a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
	[a addAction:[UIAlertAction actionWithTitle:@"Delete" style:UIAlertActionStyleDestructive handler:^(UIAlertAction *) {
		NSString *error = [Machine deleteDisk:d];
		[self reload];
		if (error)
			ShowAlert(@"The disk could not be deleted", error);
	}]];
	[self presentViewController:a animated:YES completion:nil];
}

// Nothing else can be done meanwhile
- (void)grow:(NSString *)d to:(int)mb
{
	NSString *size = size_name((unsigned long long)mb << 20);
	UIAlertController *a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Making “%@” larger", d]
		message:@"Copying its files…" preferredStyle:UIAlertControllerStyleAlert];
	[a addAction:[UIAlertAction actionWithTitle:@"Stop" style:UIAlertActionStyleCancel handler:nil]];
	[self presentViewController:a animated:YES completion:^{
		[Machine growDisk:d to:mb progress:^BOOL(double part) {
			a.message = [NSString stringWithFormat:@"%@ %.0f%%", part < 0.5 ? @"Copying its files…" : @"Checking them…", part * 100];
			return a.presentingViewController && !a.beingDismissed;	// Stop's handler would only run once it's gone
		} done:^(NSString *error) {
			void (^tell)(void) = ^{
				[self reload];
				if (error == nil)
					ShowAlert([NSString stringWithFormat:@"The disk now has %@", size], @"Its files are the same.");
				else if (error.length)
					ShowAlert(@"The disk could not be made larger", error);
			};
			if (a.presentingViewController && !a.beingDismissed)
				[a dismissViewControllerAnimated:YES completion:tell];
			else	// Stop was pressed, so it's on its way out
				dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_main_queue(), tell);
		}];
	}];
}


/*
 *  New ones
 */

- (void)browse
{
	// Old files have all kinds of names, so any file can be chosen
	UIDocumentPickerViewController *p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeItem]];
	p.allowsMultipleSelection = YES;
	p.delegate = self;
	[self presentViewController:p animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController *)picker didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls
{
	UIAlertController *a = [UIAlertController alertControllerWithTitle:urls.count == 1 ?
			[NSString stringWithFormat:@"Add “%@”", urls[0].lastPathComponent] : [NSString stringWithFormat:@"Add %d Files", (int)urls.count]
		message:@"Beige Box uses disk images in its own folder. Move takes them away from where they are now; Copy leaves them there, too."
		preferredStyle:UIAlertControllerStyleAlert];
	UIAlertAction *move = [UIAlertAction actionWithTitle:@"Move" style:UIAlertActionStyleDefault handler:^(UIAlertAction *) { [self add:urls move:YES]; }];
	[a addAction:move];
	[a addAction:[UIAlertAction actionWithTitle:@"Copy" style:UIAlertActionStyleDefault handler:^(UIAlertAction *) { [self add:urls move:NO]; }]];
	[a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
	a.preferredAction = move;
	if (picker.presentingViewController && !picker.beingDismissed)
		[picker dismissViewControllerAnimated:YES completion:^{ [self presentViewController:a animated:YES completion:nil]; }];
	else if (id<UIViewControllerTransitionCoordinator> t = picker.transitionCoordinator)
		[t animateAlongsideTransition:nil completion:^(id) { [self presentViewController:a animated:YES completion:nil]; }];
	else
		[self presentViewController:a animated:YES completion:nil];
}

- (void)add:(NSArray<NSURL *> *)urls move:(BOOL)move
{
	for (NSURL *url in urls) {
		_copying++;
		[Machine add:url disk:YES move:move done:^(NSString *name, NSString *problem) {
			self->_copying--;
			if (name && problem == nil)
				[self->_machine setDisk:name used:YES];
			if (problem)
				[self->_problems addObject:urls.count == 1 ? problem : [NSString stringWithFormat:@"%@: %@", url.lastPathComponent, problem]];
			[self reload];
			const NSUInteger row = name ? [self->_disks indexOfObject:name] : NSNotFound;
			if (row != NSNotFound)
				[self.tableView scrollToRowAtIndexPath:[NSIndexPath indexPathForRow:row inSection:SECTION_DISKS]
					atScrollPosition:UITableViewScrollPositionNone animated:YES];
			if (self->_copying == 0 && self->_problems.count) {	// Only one message can be shown
				ShowAlert(move ? @"Not everything could be moved" : @"Not everything could be copied", [self->_problems componentsJoinedByString:@"\n\n"]);
				[self->_problems removeAllObjects];
			}
		}];
	}
	[self reload];
}

- (void)moveHere:(NSString *)d
{
	NSString *why = [Machine whyDiskIsBusy:d];
	if (why)
		ShowAlert([NSString stringWithFormat:@"“%@” can't be moved now", d.lastPathComponent], why);
	else
		[self add:@[[Machine urlOfDisk:d]] move:YES];
}


/*
 *  Table
 */

- (NSInteger)numberOfSectionsInTableView:(UITableView *)t { return _elsewhere.count ? SECTIONS : SECTION_ELSEWHERE; }

- (NSInteger)tableView:(UITableView *)t numberOfRowsInSection:(NSInteger)s
{
	return s == SECTION_ADD ? 1 : s == SECTION_DISKS ? _disks.count : _elsewhere.count;
}

- (NSString *)tableView:(UITableView *)t titleForHeaderInSection:(NSInteger)s
{
	return s == SECTION_DISKS && _disks.count ? @"Mount at startup" : s == SECTION_ELSEWHERE ? @"In other folders" : nil;
}

- (NSString *)tableView:(UITableView *)t titleForFooterInSection:(NSInteger)s
{
	if (s == SECTION_ADD)
		return @"Choose disk images from the iPad, iCloud Drive or a USB drive.";
	if (s == SECTION_DISKS && _disks.count)
		return [NSString stringWithFormat:@"“%@” mounts the disks that are on each time it starts up. You can insert the others from the Disks menu while it runs. "
			"Two old Macs can share a disk if they take turns.", _machine.name];
	if (s == SECTION_ELSEWHERE)
		return @"Move these to use them as disks. The Shared folder itself is always a disk in the old Mac.";
	return nil;
}

- (UITableViewCell *)tableView:(UITableView *)t cellForRowAtIndexPath:(NSIndexPath *)path
{
	__weak DisksViewController *weak = self;
	Machine *m = _machine;
	UITableViewCell *cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
	UIListContentConfiguration *c = UIListContentConfiguration.subtitleCellConfiguration;
	c.secondaryTextProperties.color = UIColor.secondaryLabelColor;
	cell.selectionStyle = UITableViewCellSelectionStyleNone;

	if (path.section == SECTION_ADD) {
		c.text = _copying ? @"Adding…" : @"Browse for Disk Images…";
		c.textProperties.color = self.view.tintColor;
		c.image = [UIImage systemImageNamed:@"folder"];
		cell.selectionStyle = UITableViewCellSelectionStyleDefault;
		cell.accessibilityTraits = UIAccessibilityTraitButton;
		if (_copying) {
			UIActivityIndicatorView *spinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium];
			[spinner startAnimating];
			cell.accessoryView = spinner;
		}
	} else if (path.section == SECTION_DISKS) {
		NSString *d = _disks[path.row];
		NSMutableArray *about = [NSMutableArray arrayWithObject:size_name([Machine sizeOfDisk:d])];
		if ([d isEqualToString:m.startupDisk])
			[about insertObject:@"Startup disk" atIndex:0];
		if (_mounted[d])
			[about addObject:@"in the old Mac now"];
		c.text = d;
		c.secondaryText = [about componentsJoinedByString:@", "];
		c.image = [UIImage systemImageNamed:[Machine isCD:d] ? @"opticaldisc" : @"internaldrive"];
		UISwitch *sw = [UISwitch new];
		sw.on = [m usesDisk:d];
		sw.accessibilityLabel = [NSString stringWithFormat:@"Mount %@ at startup", d];
		__weak UISwitch *weak_switch = sw;
		[sw addAction:[UIAction actionWithHandler:^(UIAction *) {
			[m setDisk:d used:weak_switch.on];
			// The switch has to finish its movement first
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 3), dispatch_get_main_queue(), ^{ [weak reload]; });
		}] forControlEvents:UIControlEventValueChanged];
		UIButton *more = [UIButton buttonWithType:UIButtonTypeSystem];
		[more setImage:[UIImage systemImageNamed:@"ellipsis.circle"] forState:UIControlStateNormal];
		more.menu = [self menuForDisk:d];
		more.showsMenuAsPrimaryAction = YES;
		more.accessibilityLabel = [NSString stringWithFormat:@"More for %@", d];
		const CGSize s = sw.intrinsicContentSize;
		UIView *both = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 52 + s.width, 44)];
		more.frame = CGRectMake(0, 0, 44, 44);
		sw.frame = CGRectMake(52, (44 - s.height) / 2, s.width, s.height);
		[both addSubview:more];
		[both addSubview:sw];
		cell.accessoryView = both;
	} else {
		NSString *d = _elsewhere[path.row];
		c.text = d.lastPathComponent;
		c.secondaryText = [NSString stringWithFormat:@"In %@, %@", d.stringByDeletingLastPathComponent, size_name([Machine sizeOfDisk:d])];
		c.image = [UIImage systemImageNamed:[Machine isCD:d] ? @"opticaldisc" : @"internaldrive"];
		UIButton *b = [UIButton buttonWithType:UIButtonTypeSystem];
		[b setTitle:@"Move Here" forState:UIControlStateNormal];
		b.accessibilityLabel = [NSString stringWithFormat:@"Move %@ here", c.text];
		b.enabled = _copying == 0;
		[b addAction:[UIAction actionWithHandler:^(UIAction *) { [weak moveHere:d]; }] forControlEvents:UIControlEventTouchUpInside];
		[b sizeToFit];
		cell.accessoryView = b;
	}
	cell.contentConfiguration = c;
	return cell;
}

- (void)tableView:(UITableView *)t didSelectRowAtIndexPath:(NSIndexPath *)path
{
	[t deselectRowAtIndexPath:path animated:YES];
	if (path.section == SECTION_ADD && _copying == 0)
		[self browse];
}

- (UISwipeActionsConfiguration *)tableView:(UITableView *)t trailingSwipeActionsConfigurationForRowAtIndexPath:(NSIndexPath *)path
{
	if (path.section != SECTION_DISKS)
		return nil;
	NSString *d = _disks[path.row];
	UISwipeActionsConfiguration *s = [UISwipeActionsConfiguration configurationWithActions:@[
		[UIContextualAction contextualActionWithStyle:UIContextualActionStyleNormal title:@"Delete…"
			handler:^(UIContextualAction *, UIView *, void (^finished)(BOOL)) { finished(NO); [self askToDelete:d]; }]]];
	s.actions[0].backgroundColor = UIColor.systemRedColor;
	s.performsFirstActionWithFullSwipe = NO;
	return s;
}

- (UIContextMenuConfiguration *)tableView:(UITableView *)t contextMenuConfigurationForRowAtIndexPath:(NSIndexPath *)path point:(CGPoint)point
{
	if (path.section != SECTION_DISKS)
		return nil;
	NSString *d = _disks[path.row];
	return [UIContextMenuConfiguration configurationWithIdentifier:nil previewProvider:nil actionProvider:^UIMenu *(NSArray *) {
		return [self menuForDisk:d];
	}];
}

@end
