/*
 *  LauncherViewController.mm - Beige Box for iPad: the machines there are
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#import "App.h"

@interface MachineCell : UICollectionViewCell
@property (readonly) UIImageView *picture;
@property (readonly) UILabel *name, *state;
@property (readonly) UIButton *more;
@end

@implementation MachineCell

- (instancetype)initWithFrame:(CGRect)frame
{
	self = [super initWithFrame:frame];
	UIView *v = self.contentView;
	v.backgroundColor = UIColor.secondarySystemGroupedBackgroundColor;
	v.layer.cornerRadius = 14;
	v.clipsToBounds = YES;

	_picture = [UIImageView new];
	_picture.backgroundColor = [UIColor colorWithRed:0.89 green:0.86 blue:0.79 alpha:1];
	_picture.tintColor = [UIColor colorWithRed:0.55 green:0.51 blue:0.43 alpha:1];
	_picture.clipsToBounds = YES;
	_name = [UILabel new];
	_name.font = [UIFont preferredFontForTextStyle:UIFontTextStyleHeadline];
	_state = [UILabel new];
	_state.font = [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
	_state.textColor = UIColor.secondaryLabelColor;
	UIButtonConfiguration *c = UIButtonConfiguration.plainButtonConfiguration;
	c.image = [UIImage systemImageNamed:@"ellipsis.circle"];
	_more = [UIButton buttonWithConfiguration:c primaryAction:nil];
	_more.showsMenuAsPrimaryAction = YES;
	for (UIView *s in @[_picture, _name, _state, _more]) {
		s.translatesAutoresizingMaskIntoConstraints = NO;
		[v addSubview:s];
	}
	[NSLayoutConstraint activateConstraints:@[
		[_picture.topAnchor constraintEqualToAnchor:v.topAnchor],
		[_picture.leadingAnchor constraintEqualToAnchor:v.leadingAnchor],
		[_picture.trailingAnchor constraintEqualToAnchor:v.trailingAnchor],
		[_picture.bottomAnchor constraintEqualToAnchor:v.bottomAnchor constant:-64],
		[_name.topAnchor constraintEqualToAnchor:_picture.bottomAnchor constant:10],
		[_name.leadingAnchor constraintEqualToAnchor:v.leadingAnchor constant:16],
		[_name.trailingAnchor constraintLessThanOrEqualToAnchor:_more.leadingAnchor],
		[_state.topAnchor constraintEqualToAnchor:_name.bottomAnchor constant:2],
		[_state.leadingAnchor constraintEqualToAnchor:_name.leadingAnchor],
		[_more.trailingAnchor constraintEqualToAnchor:v.trailingAnchor constant:-4],
		[_more.centerYAnchor constraintEqualToAnchor:v.bottomAnchor constant:-32]]];
	return self;
}

- (void)setHighlighted:(BOOL)on
{
	super.highlighted = on;
	self.contentView.alpha = on ? 0.6 : 1;
}

@end


@implementation LauncherViewController {
	NSArray<Machine *> *_machines;
	NSMutableSet<Machine *> *_asleep;
}

- (instancetype)init
{
	UICollectionViewFlowLayout *l = [UICollectionViewFlowLayout new];
	l.sectionInset = UIEdgeInsetsMake(16, 24, 24, 24);
	l.minimumInteritemSpacing = l.minimumLineSpacing = 20;
	return [super initWithCollectionViewLayout:l];
}

- (void)viewDidLoad
{
	[super viewDidLoad];
	self.title = @"Beige Box";
	self.navigationController.navigationBar.prefersLargeTitles = YES;
	self.collectionView.backgroundColor = UIColor.systemGroupedBackgroundColor;
	[self.collectionView registerClass:MachineCell.class forCellWithReuseIdentifier:@"Machine"];
	__weak LauncherViewController *weak = self;
	UIBarButtonItem *add = [[UIBarButtonItem alloc] initWithPrimaryAction:[UIAction actionWithTitle:@"New Old Mac"
		image:[UIImage systemImageNamed:@"plus"] identifier:nil handler:^(UIAction *) { [weak settings:Machine.make]; }]];
	self.navigationItem.rightBarButtonItem = add;
	[NSNotificationCenter.defaultCenter addObserver:self selector:@selector(reload) name:UIApplicationDidBecomeActiveNotification object:nil];
}

- (void)viewWillAppear:(BOOL)animated
{
	[super viewWillAppear:animated];
	[self reload];
}

- (void)reload
{
	_machines = [Machine.all copy];
	_asleep = [NSMutableSet set];
	for (Machine *m in _machines)
		if (m.asleep)
			[_asleep addObject:m];
	[self.collectionView reloadData];
}

- (void)settings:(Machine *)m
{
	[self.navigationController pushViewController:[[SettingsViewController alloc] initWithMachine:m] animated:YES];
}

- (void)ask:(NSString *)title message:(NSString *)message button:(NSString *)button do:(void (^)(void))block
{
	UIAlertController *a = [UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
	[a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
	[a addAction:[UIAlertAction actionWithTitle:button style:UIAlertActionStyleDestructive handler:^(UIAlertAction *) { block(); }]];
	[self presentViewController:a animated:YES completion:nil];
}

- (UIMenu *)menuFor:(Machine *)m asleep:(BOOL)asleep
{
	__weak LauncherViewController *weak = self;
	auto item = [](NSString *title, NSString *image, void (^block)(void)) {
		return [UIAction actionWithTitle:title image:[UIImage systemImageNamed:image] identifier:nil handler:^(UIAction *) { block(); }];
	};
	NSMutableArray *items = [NSMutableArray array];
	if (asleep) {
		[items addObject:item(@"Wake Up", @"sun.max", ^{ StartMachine(m); })];
		UIAction *restart = item(@"Start Up Instead of Waking…", @"restart", ^{
			[weak ask:[NSString stringWithFormat:@"Start up “%@” again?", m.name]
				message:@"What you haven't saved in its programs is lost, as if its plug had been pulled." button:@"Start Up" do:^{
				[m forgetSleep];
				StartMachine(m);
			}];
		});
		restart.attributes = UIMenuElementAttributesDestructive;
		[items addObject:restart];
	} else {
		[items addObject:item(@"Start Up", @"power", ^{ StartMachine(m); })];
		[items addObject:item(@"Disks…", @"internaldrive", ^{
			[weak.navigationController pushViewController:[[DisksViewController alloc] initWithMachine:m] animated:YES];
		})];
		[items addObject:item(@"Settings…", @"gearshape", ^{ [weak settings:m]; })];
	}
	UIAction *remove = item(@"Delete…", @"trash", ^{
		[weak ask:[NSString stringWithFormat:@"Delete “%@”?", m.name]
			message:asleep ? @"It's asleep: what you haven't saved in its programs is lost. Its disks stay in the Files app." :
				@"This deletes its settings. Its disks stay in the Files app." button:@"Delete" do:^{
			[m remove];
			[weak reload];
		}];
	});
	remove.attributes = UIMenuElementAttributesDestructive;
	[items addObject:remove];
	return [UIMenu menuWithChildren:items];
}


/*
 *  Collection
 */

- (NSInteger)collectionView:(UICollectionView *)v numberOfItemsInSection:(NSInteger)s { return _machines.count; }

- (CGSize)collectionView:(UICollectionView *)v layout:(UICollectionViewLayout *)l sizeForItemAtIndexPath:(NSIndexPath *)path
{
	const CGFloat all = v.bounds.size.width - v.safeAreaInsets.left - v.safeAreaInsets.right - 48;
	const int columns = MAX(1, (int)((all + 20) / 320));
	const CGFloat w = floor((all - (columns - 1) * 20) / columns);
	return CGSizeMake(w, floor(w * 0.68) + 64);
}

- (void)viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)c
{
	[super viewWillTransitionToSize:size withTransitionCoordinator:c];
	[self.collectionViewLayout invalidateLayout];
}

- (UICollectionViewCell *)collectionView:(UICollectionView *)v cellForItemAtIndexPath:(NSIndexPath *)path
{
	MachineCell *cell = [v dequeueReusableCellWithReuseIdentifier:@"Machine" forIndexPath:path];
	Machine *m = _machines[path.item];
	const BOOL asleep = [_asleep containsObject:m];
	UIImage *picture = asleep ? m.picture : nil;
	cell.picture.image = picture ?: [UIImage systemImageNamed:@"desktopcomputer"
		withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:64 weight:UIImageSymbolWeightLight]];
	cell.picture.contentMode = picture ? UIViewContentModeScaleAspectFill : UIViewContentModeCenter;
	cell.name.text = m.name;
	NSString *kind = m.powerPC ? @"Power Mac" : @"68K Mac";
	cell.state.text = asleep ? [kind stringByAppendingString:@", asleep"] : m.rom ? [kind stringByAppendingString:@", off"] : @"Needs a ROM file";
	cell.more.menu = [self menuFor:m asleep:asleep];
	cell.more.accessibilityLabel = [NSString stringWithFormat:@"More for %@", m.name];
	cell.isAccessibilityElement = NO;
	return cell;
}

- (void)collectionView:(UICollectionView *)v didSelectItemAtIndexPath:(NSIndexPath *)path
{
	Machine *m = _machines[path.item];
	if (m.rom)
		StartMachine(m);
	else
		[self settings:m];
}

- (UIContextMenuConfiguration *)collectionView:(UICollectionView *)v contextMenuConfigurationForItemsAtIndexPaths:(NSArray<NSIndexPath *> *)paths point:(CGPoint)p
{
	if (paths.count != 1)
		return nil;
	Machine *m = _machines[paths[0].item];
	const BOOL asleep = [_asleep containsObject:m];
	return [UIContextMenuConfiguration configurationWithIdentifier:nil previewProvider:nil actionProvider:^UIMenu *(NSArray *) {
		return [self menuFor:m asleep:asleep];
	}];
}

@end
