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

- (void)viewWillAppear:(BOOL)animated
{
	[super viewWillAppear:animated];
	[self reload];
}

- (void)reload
{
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
	} else if (path.section == SECTION_DISKS) {
		int used = 0;
		NSArray *disks = m.disks;
		for (NSString *d in disks)
			used += [m usesDisk:d];
		c = UIListContentConfiguration.valueCellConfiguration;
		c.text = m.startupDisk ?: @"No Startup Disk";
		c.secondaryText = disks.count ? [NSString stringWithFormat:@"%d of %d mount at startup", used, (int)disks.count] : @"Add one";
		c.image = [UIImage systemImageNamed:@"internaldrive"];
		cell.selectionStyle = UITableViewCellSelectionStyleDefault;
		cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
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
	if (path.section == SECTION_DISKS)
		[self.navigationController pushViewController:[[DisksViewController alloc] initWithMachine:_machine] animated:YES];
	else if (path.section == SECTION_ROM) {
		if (_copying)
			return;
		// Old files have all kinds of names, so any file can be chosen
		UIDocumentPickerViewController *p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeItem]];
		p.delegate = self;
		[self presentViewController:p animated:YES completion:nil];
	} else if (path.section == SECTION_START && self.ready)
		[self start];
}

- (void)documentPicker:(UIDocumentPickerViewController *)picker didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls
{
	_copying++;
	[self reload];
	[Machine add:urls.firstObject disk:NO move:NO done:^(NSString *name, NSString *problem) {
		self->_copying--;
		if (name && [Machine.roms containsObject:name])
			self->_machine.rom = name;
		else if (problem)
			ShowAlert(@"Could not copy the file", problem);
		else
#ifdef BEIGEBOX_POWERPC
			ShowAlert(@"This isn't a ROM Beige Box can use", @"It needs a file of 4 MB whose name ends in .rom or .bin.");
#else
			ShowAlert(@"This isn't a ROM Beige Box can use", @"It needs a file of 512 KB or 1 MB whose name ends in .rom or .bin.");
#endif
		[self reload];
	}];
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
