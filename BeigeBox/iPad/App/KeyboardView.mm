/*
 *  KeyboardView.mm - Beige Box for iPad: a Mac keyboard on the screen
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */


#import "App.h"
#include <vector>

// The keys as on a US keyboard. The old Mac makes characters of them with its own layout
struct Key {
	const char *name, *shifted;		// What's on it, and above that
	int code;
	float width;
	const char *spoken;				// For VoiceOver, if the name doesn't do
};

static const int HIDE = -1;

static const std::vector<std::vector<Key>> ROWS = {
	{{"esc", 0, 0x35, 1, "Escape"}, {"`", "~", 0x32, 1}, {"1", "!", 0x12, 1}, {"2", "@", 0x13, 1}, {"3", "#", 0x14, 1},
	 {"4", "$", 0x15, 1}, {"5", "%", 0x17, 1}, {"6", "^", 0x16, 1}, {"7", "&", 0x1a, 1}, {"8", "*", 0x1c, 1},
	 {"9", "(", 0x19, 1}, {"0", ")", 0x1d, 1}, {"-", "_", 0x1b, 1}, {"=", "+", 0x18, 1}, {"delete", 0, 0x33, 1.5}},
	{{"tab", 0, 0x30, 1.5}, {"Q", 0, 0x0c, 1}, {"W", 0, 0x0d, 1}, {"E", 0, 0x0e, 1}, {"R", 0, 0x0f, 1}, {"T", 0, 0x11, 1},
	 {"Y", 0, 0x10, 1}, {"U", 0, 0x20, 1}, {"I", 0, 0x22, 1}, {"O", 0, 0x1f, 1}, {"P", 0, 0x23, 1}, {"[", "{", 0x21, 1},
	 {"]", "}", 0x1e, 1}, {"\\", "|", 0x2a, 2}},
	{{"caps", 0, 0x39, 2, "Caps Lock"}, {"A", 0, 0x00, 1}, {"S", 0, 0x01, 1}, {"D", 0, 0x02, 1}, {"F", 0, 0x03, 1},
	 {"G", 0, 0x05, 1}, {"H", 0, 0x04, 1}, {"J", 0, 0x26, 1}, {"K", 0, 0x28, 1}, {"L", 0, 0x25, 1}, {";", ":", 0x29, 1},
	 {"'", "\"", 0x27, 1}, {"return", 0, 0x24, 2.5}},
	{{"shift", 0, 0x38, 2.5}, {"Z", 0, 0x06, 1}, {"X", 0, 0x07, 1}, {"C", 0, 0x08, 1}, {"V", 0, 0x09, 1}, {"B", 0, 0x0b, 1},
	 {"N", 0, 0x2d, 1}, {"M", 0, 0x2e, 1}, {",", "<", 0x2b, 1}, {".", ">", 0x2f, 1}, {"/", "?", 0x2c, 1},
	 {"shift", 0, 0x38, 1}, {"↑", 0, 0x3e, 1, "Up"}, {"⌨︎", "hide", HIDE, 1, "Hide Keyboard"}},
	{{"control", 0, 0x36, 1.5}, {"option", 0, 0x3a, 1.5}, {"⌘", "command", 0x37, 1.75, "Command"}, {"", 0, 0x31, 6, "Space"},
	 {"⌘", "command", 0x37, 1.75, "Command"}, {"←", 0, 0x3b, 1, "Left"}, {"↓", 0, 0x3d, 1, "Down"}, {"→", 0, 0x3c, 1, "Right"}},
};

static const CGFloat GAP = 6;
static const int CAPS_LOCK = 0x39;

static bool is_modifier(int code)
{
	return code == 0x36 || code == 0x37 || code == 0x38 || code == 0x3a;
}


/*
 *  One key
 */

@interface KeyView : UIControl
@property int code;
@property CGFloat units;
@property (nonatomic) BOOL lit, locked;
- (void)look;
@end

@implementation KeyView

- (void)look
{
	self.backgroundColor = _locked ? UIColor.systemBlueColor : _lit ? [UIColor.systemBlueColor colorWithAlphaComponent:0.55] :
		self.highlighted ? [UIColor colorWithWhite:0.6 alpha:1] : [UIColor colorWithWhite:0.3 alpha:1];
	self.accessibilityValue = _locked ? @"locked" : _lit ? @"on" : nil;
}

- (void)setLit:(BOOL)lit { _lit = lit; [self look]; }
- (void)setLocked:(BOOL)locked { _locked = locked; [self look]; }
- (void)setHighlighted:(BOOL)h { [super setHighlighted:h]; [self look]; }

@end


/*
 *  The keyboard
 */

@implementation KeyboardView {
	std::vector<std::vector<KeyView *>> _rows;
	NSMutableSet<KeyView *> *_held;			// Modifiers a finger is on
	BOOL _used;								// Another key or a click came meanwhile
	NSMutableDictionary<NSNumber *, NSNumber *> *_when;		// Modifiers were last tapped
}

- (instancetype)initWithFrame:(CGRect)frame
{
	self = [super initWithFrame:frame];
	self.backgroundColor = [UIColor colorWithWhite:0.13 alpha:1];
	self.multipleTouchEnabled = YES;
	_held = [NSMutableSet set];
	_when = [NSMutableDictionary dictionary];
	for (const auto &row : ROWS) {
		std::vector<KeyView *> views;
		for (const Key &k : row) {
			KeyView *v = [KeyView new];
			v.code = k.code;
			v.units = k.width;
			v.layer.cornerRadius = 7;
			v.isAccessibilityElement = YES;
			v.accessibilityLabel = k.spoken ? @(k.spoken) : @(k.name);
			v.accessibilityTraits = UIAccessibilityTraitKeyboardKey;
			UILabel *label = [UILabel new];
			const bool word = strlen(k.name) > 1 && isalpha(k.name[0]);
			NSMutableAttributedString *text = [NSMutableAttributedString new];
			NSDictionary *small = @{NSFontAttributeName: [UIFont systemFontOfSize:12]};
			if (k.shifted)
				[text appendAttributedString:[[NSAttributedString alloc] initWithString:[@(k.shifted) stringByAppendingString:@"\n"]
					attributes:strlen(k.shifted) > 1 ? small : @{NSFontAttributeName: [UIFont systemFontOfSize:15]}]];
			[text appendAttributedString:[[NSAttributedString alloc] initWithString:@(k.name)
				attributes:word ? small : @{NSFontAttributeName: [UIFont systemFontOfSize:k.shifted ? 17 : 21]}]];
			label.attributedText = text;
			label.numberOfLines = 2;
			label.textAlignment = NSTextAlignmentCenter;
			label.textColor = UIColor.whiteColor;
			label.adjustsFontSizeToFitWidth = YES;
			label.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
			[v addSubview:label];
			[v addTarget:self action:@selector(down:) forControlEvents:UIControlEventTouchDown];
			[v addTarget:self action:@selector(up:) forControlEvents:UIControlEventTouchUpInside | UIControlEventTouchUpOutside | UIControlEventTouchCancel];
			[v look];
			[self addSubview:v];
			views.push_back(v);
		}
		_rows.push_back(views);
	}
	return self;
}

- (void)layoutSubviews
{
	[super layoutSubviews];
	const CGRect area = CGRectInset(UIEdgeInsetsInsetRect(self.bounds, self.safeAreaInsets), GAP / 2, GAP / 2);
	const CGFloat height = area.size.height / _rows.size();
	for (size_t i = 0; i < _rows.size(); i++) {
		CGFloat units = 0, x = area.origin.x;
		for (KeyView *v : _rows[i])
			units += v.units;
		for (KeyView *v : _rows[i]) {
			const CGFloat width = area.size.width * v.units / units;
			v.frame = CGRectInset(CGRectMake(x, area.origin.y + i * height, width, height), GAP / 2, GAP / 2);
			v.subviews.firstObject.frame = CGRectInset(v.bounds, 2, 0);
			x += width;
		}
	}
}

- (void)each:(int)code do:(void (^)(KeyView *))block		// Some are there twice
{
	for (const auto &row : _rows)
		for (KeyView *v : row)
			if (v.code == code)
				block(v);
}


/*
 *  Modifiers: tap for the next key or click, tap twice to lock, or hold like on any keyboard
 */

- (void)release:(int)code
{
	[self each:code do:^(KeyView *v) { v.lit = v.locked = NO; }];
	self.key(code, NO);
}

- (void)usedAt:(CFTimeInterval)time
{
	if (_held.count)
		_used = YES;
	for (const auto &row : _rows)
		for (KeyView *v : row)
			if (is_modifier(v.code) && v.lit && !v.locked && [_when[@(v.code)] doubleValue] < time && ![self holds:v.code])
				[self release:v.code];
}

- (BOOL)holds:(int)code
{
	for (KeyView *v in _held)
		if (v.code == code)
			return YES;
	return NO;
}

- (void)reset
{
	[_held removeAllObjects];
	for (const auto &row : _rows)
		for (KeyView *v : row)
			if (is_modifier(v.code))
				v.lit = v.locked = NO;
}

- (void)down:(KeyView *)v
{
	const int code = v.code;
	if (code == HIDE)
		return;
	if (code == CAPS_LOCK) {
		v.locked = !v.locked;
		self.key(code, v.locked);
	} else if (!is_modifier(code))
		self.key(code, YES);
	else {
		const CFTimeInterval now = CACurrentMediaTime(), last = [_when[@(code)] doubleValue];
		_when[@(code)] = @(now);
		[_held addObject:v];
		_used = NO;
		if (v.locked || (v.lit && now - last > 0.4))
			_used = YES;			// Lets go of it when the finger comes up
		else if (v.lit)
			[self each:code do:^(KeyView *k) { k.locked = YES; }];
		else {
			[self each:code do:^(KeyView *k) { k.lit = YES; }];
			self.key(code, YES);
		}
	}
}

- (void)up:(KeyView *)v
{
	const int code = v.code;
	if (code == HIDE)
		self.hide();
	else if (is_modifier(code)) {
		if (![_held containsObject:v])
			return;
		[_held removeObject:v];
		if (_used)
			[self release:code];
	} else if (code != CAPS_LOCK) {
		self.key(code, NO);
		[self usedAt:CACurrentMediaTime()];
	}
}

@end
