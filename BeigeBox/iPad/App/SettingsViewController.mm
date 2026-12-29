/*
 *  SettingsViewController.mm - Beige Box for iPad: the screen before the old Mac starts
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

enum { SECTION_NAME, SECTION_ROM, SECTION_DISKS, SECTION_MACHINE, SECTION_START, SECTIONS };

@interface SettingsViewController () <UIDocumentPickerDelegate, UITextFieldDelegate>
@end

@implementation SettingsViewController {
	Machine *_machine;
	NSArray<NSString *> *_disks;
	int _copying;
}

- (instancetype)initWithMachine:(Machine *)machine
{
	self = [super initWithStyle:UITableViewStyleInsetGrouped];
	_machine = machine;
	return self;
}

- (void)viewDidLoad
{
	[super viewDidLoad];
	self.title = _machine.name;
	self.tableView.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
	// Files may have come in through the Files app
	[NSNotificationCenter.defaultCenter addObserver:self selector:@selector(reload) name:UIApplicationDidBecomeActiveNotification object:nil];
	[self reload];
}

- (void)reload
{
	_disks = _machine.disks;
	[self.tableView reloadData];
}

- (BOOL)ready
{
	return _machine.rom != nil && _copying == 0;
}


/*
 *  Table
 */

- (NSInteger)numberOfSectionsInTableView:(UITableView *)t { return SECTIONS; }

- (NSInteger)tableView:(UITableView *)t numberOfRowsInSection:(NSInteger)s
{
	switch (s) {
		case SECTION_DISKS: return _disks.count + 1;
		case SECTION_MACHINE: return 2;
		default: return 1;
	}
}

- (NSString *)tableView:(UITableView *)t titleForHeaderInSection:(NSInteger)s
{
	return s == SECTION_NAME ? @"Name" : s == SECTION_ROM ? @"ROM" : s == SECTION_DISKS ? @"Disks" : s == SECTION_MACHINE ? @"Old Mac" : nil;
}

- (NSString *)tableView:(UITableView *)t titleForFooterInSection:(NSInteger)s
{
	if (s == SECTION_ROM)
#ifdef BEIGEBOX_POWERPC
		return @"A ROM file of 4 MB from a Power Mac, such as a Power Macintosh 6500.";
#else
		return @"A ROM file from a 68K Mac, such as a Quadra 650.";
#endif
	if (s == SECTION_DISKS)
		return @"Beige Box works on its own copies, in its folder in the Files app. The old Mac starts up from the first disk, and two old Macs can share one if they take turns. The Shared folder there is a disk in the old Mac, too.";
	return nil;
}

- (UIButton *)popUp:(NSArray<UIAction *> *)actions
{
	UIButton *b = [UIButton buttonWithType:UIButtonTypeSystem];
	b.menu = [UIMenu menuWithChildren:actions];
	b.showsMenuAsPrimaryAction = b.changesSelectionAsPrimaryAction = YES;
	[b sizeToFit];
	return b;
}

- (UIAction *)choice:(NSString *)title chosen:(BOOL)chosen do:(void (^)(void))block
{
	UIAction *a = [UIAction actionWithTitle:title image:nil identifier:nil handler:^(UIAction *) { block(); }];
	a.state = chosen ? UIMenuElementStateOn : UIMenuElementStateOff;
	return a;
}

static NSString *size_name(unsigned long long bytes)
{
	const double mb = bytes / 1048576.0;
	return mb >= 1000 ? [NSString stringWithFormat:@"%.2g GB", mb / 1024] : [NSString stringWithFormat:@"%.3g MB", mb];
}

- (UIMenu *)menuForDisk:(NSString *)d
{
	__weak SettingsViewController *weak = self;
	Machine *m = _machine;
	NSMutableArray *items = [NSMutableArray array];
	[items addObject:[UIAction actionWithTitle:@"Start Up from This Disk" image:[UIImage systemImageNamed:@"power"] identifier:nil
		handler:^(UIAction *) { [m startUpFrom:d]; [weak reload]; }]];
	NSMutableArray *sizes = [NSMutableArray array];
	for (NSNumber *mb in [Machine largerSizesForDisk:d])
		[sizes addObject:[self choice:size_name(mb.unsignedLongLongValue << 20) chosen:NO do:^{ [weak grow:d to:mb.intValue]; }]];
	if (sizes.count)
		[items addObject:[UIMenu menuWithTitle:@"Make Larger" image:[UIImage systemImageNamed:@"arrow.up.left.and.arrow.down.right"]
			identifier:nil options:0 children:sizes]];
	return [UIMenu menuWithChildren:items];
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

- (UITableViewCell *)tableView:(UITableView *)t cellForRowAtIndexPath:(NSIndexPath *)path
{
	Machine *m = _machine;
	UITableViewCell *cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
	UIListContentConfiguration *c = UIListContentConfiguration.cellConfiguration;
	cell.selectionStyle = UITableViewCellSelectionStyleNone;
	NSMutableArray *actions = [NSMutableArray array];

	if (path.section == SECTION_NAME) {
		UITextField *f = [[UITextField alloc] initWithFrame:CGRectInset(cell.contentView.bounds, 20, 0)];
		f.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
		f.text = m.name;
		f.accessibilityLabel = @"Name";
		f.clearButtonMode = UITextFieldViewModeWhileEditing;
		f.returnKeyType = UIReturnKeyDone;
		f.delegate = self;
		[cell.contentView addSubview:f];
		return cell;
	} else if (path.section == SECTION_ROM) {
		NSString *rom = m.rom;
		c.text = rom ?: @"Choose a ROM File…";
		c.image = [UIImage systemImageNamed:@"memorychip"];
		if (rom == nil)
			c.textProperties.color = self.view.tintColor;
		cell.selectionStyle = UITableViewCellSelectionStyleDefault;
		if (Machine.roms.count > 1) {
			for (NSString *r in Machine.roms)
				[actions addObject:[self choice:r chosen:[r isEqualToString:rom] do:^{ m.rom = r; [self reload]; }]];
			cell.accessoryView = [self popUp:actions];
		}
	} else if (path.section == SECTION_DISKS && path.row < (NSInteger)_disks.count) {
		NSString *d = _disks[path.row];
		c.text = d;
		NSString *size = size_name([Machine sizeOfDisk:d]);
		c.secondaryText = path.row == 0 && [m usesDisk:d] ? [@"Startup disk, " stringByAppendingString:size] : size;
		c.image = [UIImage systemImageNamed:@"internaldrive"];
		UISwitch *sw = [UISwitch new];
		sw.on = [m usesDisk:d];
		sw.accessibilityLabel = d;
		__weak UISwitch *weak = sw;
		[sw addAction:[UIAction actionWithHandler:^(UIAction *) { [m setDisk:d used:weak.on]; [self reload]; }] forControlEvents:UIControlEventValueChanged];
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
	} else if (path.section == SECTION_DISKS) {
		c.text = _copying ? @"Copying…" : @"Add a Disk Image…";
		c.textProperties.color = self.view.tintColor;
		c.image = [UIImage systemImageNamed:@"plus"];
		cell.selectionStyle = UITableViewCellSelectionStyleDefault;
		if (_copying) {
			UIActivityIndicatorView *spinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium];
			[spinner startAnimating];
			cell.accessoryView = spinner;
		}
	} else if (path.section == SECTION_MACHINE && path.row == 0) {
		c.text = @"Memory";
#ifdef BEIGEBOX_POWERPC
		NSArray<NSNumber *> *sizes = @[@64, @128, @256, @512];
#else
		NSArray<NSNumber *> *sizes = @[@14, @32, @64, @128];
#endif
		for (NSNumber *mb in sizes)
			[actions addObject:[self choice:[NSString stringWithFormat:@"%@ MB", mb] chosen:m.memory == mb.intValue do:^{ m.memory = mb.intValue; }]];
		cell.accessoryView = [self popUp:actions];
	} else if (path.section == SECTION_MACHINE) {
		c.text = @"Screen";
		[actions addObject:[self choice:@"Fills the iPad" chosen:m.screenSize.width == 0 do:^{ m.screenSize = CGSizeZero; }]];
		for (NSValue *v in @[@(CGSizeMake(640, 480)), @(CGSizeMake(832, 624)), @(CGSizeMake(1024, 768))]) {
			const CGSize s = v.CGSizeValue;
			[actions addObject:[self choice:[NSString stringWithFormat:@"%.0f × %.0f", s.width, s.height]
				chosen:CGSizeEqualToSize(s, m.screenSize) do:^{ m.screenSize = s; }]];
		}
		cell.accessoryView = [self popUp:actions];
	} else {
		c.text = @"Start";
		c.textProperties.alignment = UIListContentTextAlignmentCenter;
		c.textProperties.font = [UIFont preferredFontForTextStyle:UIFontTextStyleHeadline];
		c.textProperties.color = self.ready ? self.view.tintColor : UIColor.tertiaryLabelColor;
		cell.selectionStyle = self.ready ? UITableViewCellSelectionStyleDefault : UITableViewCellSelectionStyleNone;
		cell.accessibilityTraits = UIAccessibilityTraitButton | (self.ready ? 0 : UIAccessibilityTraitNotEnabled);
	}
	cell.contentConfiguration = c;
	return cell;
}

- (void)tableView:(UITableView *)t didSelectRowAtIndexPath:(NSIndexPath *)path
{
	[t deselectRowAtIndexPath:path animated:YES];
	if (path.section == SECTION_ROM || (path.section == SECTION_DISKS && path.row == (NSInteger)_disks.count)) {
		if (_copying)
			return;
		// Old files have all kinds of names, so any file can be chosen
		UIDocumentPickerViewController *p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeItem]];
		p.allowsMultipleSelection = path.section == SECTION_DISKS;
		p.delegate = self;
		[self presentViewController:p animated:YES completion:nil];
	} else if (path.section == SECTION_START && self.ready)
		[self start];
}

- (UISwipeActionsConfiguration *)tableView:(UITableView *)t trailingSwipeActionsConfigurationForRowAtIndexPath:(NSIndexPath *)path
{
	return nil;			// Disks are deleted in the Files app, where they can be brought back
}

- (UIContextMenuConfiguration *)tableView:(UITableView *)t contextMenuConfigurationForRowAtIndexPath:(NSIndexPath *)path point:(CGPoint)point
{
	if (path.section != SECTION_DISKS || path.row >= (NSInteger)_disks.count)
		return nil;
	NSString *d = _disks[path.row];
	return [UIContextMenuConfiguration configurationWithIdentifier:nil previewProvider:nil actionProvider:^UIMenu *(NSArray *) {
		return [self menuForDisk:d];
	}];
}

- (void)documentPicker:(UIDocumentPickerViewController *)picker didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls
{
	const BOOL rom = !picker.allowsMultipleSelection;
	for (NSURL *url in urls) {
		_copying++;
		NSSet *before = [NSSet setWithArray:Machine.roms];
		[Machine add:url done:^(NSString *name, NSError *error) {
			self->_copying--;
			if (error)
				ShowAlert(@"Could not copy the file", error.localizedDescription);
			else if (rom) {
				NSMutableSet *added = [NSMutableSet setWithArray:Machine.roms];
				[added minusSet:before];
				if (added.count)
					self->_machine.rom = added.anyObject;
				else
#ifdef BEIGEBOX_POWERPC
					ShowAlert(@"This isn't a ROM Beige Box can use", @"It needs a file of 4 MB whose name ends in .rom or .bin.");
#else
					ShowAlert(@"This isn't a ROM Beige Box can use", @"It needs a file of 512 KB or 1 MB whose name ends in .rom or .bin.");
#endif
			}
			else
				[self->_machine setDisk:name used:YES];
			[self reload];
		}];
	}
	[self reload];
}

- (void)textFieldDidEndEditing:(UITextField *)f
{
	NSString *name = [f.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
	if (name.length)
		_machine.name = name;
	f.text = self.title = _machine.name;
}

- (BOOL)textFieldShouldReturn:(UITextField *)f
{
	return [f resignFirstResponder];
}

- (void)start
{
	[self.view endEditing:YES];
	StartMachine(_machine);
}

@end
