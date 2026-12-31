/*
 *  MIDIViewController.mm - Beige Box for iPad: connections between the old Mac and MIDI devices
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#import "App.h"
#include "ios_core.h"
#include "midi_coremidi.h"

// Sections: modem port plays to, modem port listens to, printer port plays to, ...
@implementation MIDIViewController {
	std::vector<MIDIHostPort> _ports[4];
	NSTimer *_timer;
}

- (instancetype)init
{
	return [super initWithStyle:UITableViewStyleInsetGrouped];
}

- (void)viewDidLoad
{
	[super viewDidLoad];
	self.title = @"MIDI Connections";
	self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone
		target:self action:@selector(done)];
	[self look];
}

- (void)viewWillAppear:(BOOL)animated
{
	[super viewWillAppear:animated];
	__weak MIDIViewController *weak = self;		// Devices come and go
	[_timer invalidate];
	_timer = [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *) { [weak look]; }];
}

- (void)viewDidDisappear:(BOOL)animated
{
	[super viewDidDisappear:animated];
	[_timer invalidate];
}

- (void)done
{
	[self dismissViewControllerAnimated:YES completion:nil];
}

- (void)look
{
	bool changed = false;
	for (int s = 0; s < 4; s++) {
		std::vector<MIDIHostPort> now = MIDIBridgeHostPorts(CoreMIDIPort(s / 2), s % 2);
		bool same = now.size() == _ports[s].size();
		for (size_t i = 0; same && i < now.size(); i++)
			same = now[i].id == _ports[s][i].id && now[i].name == _ports[s][i].name &&
				now[i].present == _ports[s][i].present && now[i].connected == _ports[s][i].connected;
		changed |= !same;
		_ports[s] = now;
	}
	if (changed)
		[self.tableView reloadData];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView *)t { return 4; }
- (NSInteger)tableView:(UITableView *)t numberOfRowsInSection:(NSInteger)s { return MAX(1, (NSInteger)_ports[s].size()); }

- (NSString *)tableView:(UITableView *)t titleForHeaderInSection:(NSInteger)s
{
	return @[@"Modem port plays to", @"Modem port listens to", @"Printer port plays to", @"Printer port listens to"][s];
}

- (NSString *)tableView:(UITableView *)t titleForFooterInSection:(NSInteger)s
{
	if (s != 3)
		return nil;
	return [NSString stringWithFormat:@"Other music apps on this iPad can also connect to the ports “%s” and “%s”.",
		MIDIBridgeName(CoreMIDIPort(0)), MIDIBridgeName(CoreMIDIPort(1))];
}

- (UITableViewCell *)tableView:(UITableView *)t cellForRowAtIndexPath:(NSIndexPath *)path
{
	UITableViewCell *cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
	UIListContentConfiguration *c = UIListContentConfiguration.cellConfiguration;
	cell.selectionStyle = UITableViewCellSelectionStyleNone;
	const std::vector<MIDIHostPort> &ports = _ports[path.section];
	if (ports.empty()) {
		c.text = @"No MIDI devices";
		c.textProperties.color = UIColor.secondaryLabelColor;
	} else {
		const MIDIHostPort p = ports[path.row];
		NSString *name = @(p.name.c_str());
		c.text = name;
		c.secondaryText = p.present ? nil : @"Not connected to the iPad now";
		UISwitch *sw = [UISwitch new];
		sw.on = p.connected;
		sw.accessibilityLabel = name;
		const int section = (int)path.section;
		__weak UISwitch *weak = sw;
		[sw addAction:[UIAction actionWithHandler:^(UIAction *) {
			MIDIBridgeConnect(CoreMIDIPort(section / 2), section % 2, p.id, name.UTF8String, weak.on);
			[Machine.running saveMIDIConnections];
			[self look];
		}] forControlEvents:UIControlEventValueChanged];
		cell.accessoryView = sw;
	}
	cell.contentConfiguration = c;
	return cell;
}

@end
