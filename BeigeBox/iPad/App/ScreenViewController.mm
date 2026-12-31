/*
 *  ScreenViewController.mm - Beige Box for iPad: the old Mac's screen, pointer and keyboard
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#import "App.h"
#import <GameController/GameController.h>
#include <map>
#include <set>
#include "ios_core.h"
#include "midi_monitor.h"

/*
 *  USB key codes to the old Mac's
 */

static int mac_key(UIKeyboardHIDUsage usage)
{
	static const uint8_t letters[26] = {		// A to Z
		0x00, 0x0b, 0x08, 0x02, 0x0e, 0x03, 0x05, 0x04, 0x22, 0x26, 0x28, 0x25, 0x2e,
		0x2d, 0x1f, 0x23, 0x0c, 0x0f, 0x01, 0x11, 0x20, 0x09, 0x0d, 0x07, 0x10, 0x06};
	static const uint8_t digits[10] = {0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1a, 0x1c, 0x19, 0x1d};	// 1 to 0
	static const uint8_t function[15] = {
		0x7a, 0x78, 0x63, 0x76, 0x60, 0x61, 0x62, 0x64, 0x65, 0x6d, 0x67, 0x6f, 0x69, 0x6b, 0x71};
	static const std::map<int, int> others = {
		{0x28, 0x24}, {0x29, 0x35}, {0x2a, 0x33}, {0x2b, 0x30}, {0x2c, 0x31},	// Return, Esc, Delete, Tab, Space
		{0x2d, 0x1b}, {0x2e, 0x18}, {0x2f, 0x21}, {0x30, 0x1e}, {0x31, 0x2a}, {0x32, 0x2a},
		{0x33, 0x29}, {0x34, 0x27}, {0x35, 0x32}, {0x36, 0x2b}, {0x37, 0x2f}, {0x38, 0x2c},
		{0x49, 0x72}, {0x4a, 0x73}, {0x4b, 0x74}, {0x4c, 0x75}, {0x4d, 0x77}, {0x4e, 0x79},
		{0x4f, 0x3c}, {0x50, 0x3b}, {0x51, 0x3d}, {0x52, 0x3e},					// Arrows
		{0x53, 0x47}, {0x54, 0x4b}, {0x55, 0x43}, {0x56, 0x4e}, {0x57, 0x45}, {0x58, 0x4c},	// Keypad
		{0x59, 0x53}, {0x5a, 0x54}, {0x5b, 0x55}, {0x5c, 0x56}, {0x5d, 0x57}, {0x5e, 0x58},
		{0x5f, 0x59}, {0x60, 0x5b}, {0x61, 0x5c}, {0x62, 0x52}, {0x63, 0x41}, {0x67, 0x51},
		{0x64, 0x0a},															// Key next to the left Shift
		{0xe0, 0x36}, {0xe1, 0x38}, {0xe2, 0x3a}, {0xe3, 0x37},					// Control, Shift, Option, Command
		{0xe4, 0x36}, {0xe5, 0x38}, {0xe6, 0x3a}, {0xe7, 0x37}};
	const int u = (int)usage;
	if (u >= 0x04 && u <= 0x1d)
		return letters[u - 0x04];
	if (u >= 0x1e && u <= 0x27)
		return digits[u - 0x1e];
	if (u >= 0x3a && u <= 0x48)
		return function[u - 0x3a];
	const auto i = others.find(u);
	return i == others.end() ? -1 : i->second;
}

static bool is_modifier_usage(int usage)
{
	return usage >= 0xe0 && usage <= 0xe7;
}

// Only for finding out what an iPad does: Command, Option and Control and what's pressed with them
static void KeyLog(const char *what, int usage, long flags)
{
#ifdef BEIGEBOX_SPEED_TEST
	const long modifiers = UIKeyModifierCommand | UIKeyModifierAlternate | UIKeyModifierControl;
	static int lines = 0;
	if ((!is_modifier_usage(usage) && !(flags & modifiers)) || lines++ > 2000)
		return;
	NSString *path = [NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"keys.txt"];
	if (FILE *f = fopen(path.fileSystemRepresentation, lines == 1 ? "w" : "a")) {
		fprintf(f, "%.3f %s %02x %lx\n", CACurrentMediaTime(), what, usage, flags);
		fclose(f);
	}
#endif
}

static NSString *const TRACKPAD_KEY = @"TouchIsTrackpad";

static bool TouchIsTrackpad(void)
{
	return [NSUserDefaults.standardUserDefaults boolForKey:TRACKPAD_KEY];
}

static const int MAC_CAPS_LOCK = 0x39, MAC_ESCAPE = 0x35, MAC_POWER = 0x7f, MAC_SPACE = 0x31;


/*
 *  The screen
 */

@interface ScreenView : UIView <UIPointerInteractionDelegate, UIGestureRecognizerDelegate>
@property (copy) void (^clicked)(CFTimeInterval pressed_at);
@property (copy) void (^allKeysUp)(void);
- (void)code:(int)code down:(BOOL)down;
- (void)letGo;
@property (readonly) UIImage *image;
@end

@implementation ScreenView {
	CALayer *_picture;
	CADisplayLink *_link;
	int _width, _height;			// Of the old Mac's screen
	std::set<int> _keys;			// Keys that are down in the old Mac
	std::set<int> _added;			// Those that only the flags of another key told about
	std::map<int, CFTimeInterval> _told_at;	// When it last did. USB codes
	bool _caps;
	UITouch *_touch;				// The one that's the old Mac's mouse button
	int _button;
	bool _pressed;					// The old Mac has been told
	bool _dragging;					// The old Mac has seen that, so the pointer may move on
	CFTimeInterval _pressed_at, _released_at;
	unsigned _clicks;				// Counts them, for clicks that are held back
	CGPoint _scroll;				// Rest that didn't make a whole line
	CGPoint _pointer;				// In the old Mac's pixels
	CGFloat _zoom;					// The screen is magnified, 1 = no
	CGPoint _pan;					// Its middle is that far from the view's
	bool _program_zooms;			// This pinch is for the program in front
	CGFloat _pinched;				// What it has changed since the last step, as a factor
	CGFloat _spread;				// Distance of two fingers
	bool _hand;						// Two fingers hold Photoshop's hand tool
	unsigned _hands;				// Counts them, for steps that are held back
	CGPoint _hand_from, _hand_to;	// In the old Mac's pixels
	bool _pinching;					// On the trackpad
	unsigned _releases;				// Counts them, for one that a Pencil doesn't wait for
	CFTimeInterval _pencil_at;		// The Pencil was last used

	// Fingers
	NSMutableArray<UITouch *> *_fingers;
	enum { NOTHING, WAITING, POINTING, HOLDING, TWO, SCROLLING, PINCHING } _gesture;
	unsigned _gestures;				// Counts them, for the one that may become holding
	CGPoint _start, _last;			// Where the finger came down, and was last
	CGPoint _anchor;				// Where the pointer was put for that
	CFTimeInterval _began;
	CGPoint _held;					// Where the finger was when holding began
	bool _moved;					// Far enough since then to drag
	bool _steady;					// The Pencil points, and doesn't draw
	CGPoint _tapped;				// The last tap, for double-clicks
	CFTimeInterval _tapped_at;
	CAShapeLayer *_ring;
}

- (instancetype)initWithFrame:(CGRect)frame
{
	self = [super initWithFrame:frame];
	self.backgroundColor = UIColor.blackColor;
	_picture = [CALayer layer];
	_picture.actions = @{@"contents": NSNull.null, @"bounds": NSNull.null, @"position": NSNull.null};
	_picture.opaque = YES;
	[self.layer addSublayer:_picture];

	self.multipleTouchEnabled = YES;
	_zoom = 1;
	_fingers = [NSMutableArray array];
	_ring = [CAShapeLayer layer];		// Shows that holding has picked something up
	_ring.path = [UIBezierPath bezierPathWithArcCenter:CGPointZero radius:36 startAngle:0 endAngle:2 * M_PI clockwise:YES].CGPath;
	_ring.fillColor = [UIColor.systemBlueColor colorWithAlphaComponent:0.15].CGColor;
	_ring.strokeColor = UIColor.systemBlueColor.CGColor;
	_ring.lineWidth = 3;
	_ring.opacity = 0;
	_ring.actions = @{@"position": NSNull.null};
	[self.layer addSublayer:_ring];

	self.isAccessibilityElement = YES;
	self.accessibilityLabel = @"The old Mac's screen";
	self.accessibilityTraits = UIAccessibilityTraitAllowsDirectInteraction;

	// The old Mac draws its own pointer
	[self addInteraction:[[UIPointerInteraction alloc] initWithDelegate:self]];
	UIHoverGestureRecognizer *hover = [[UIHoverGestureRecognizer alloc] initWithTarget:self action:@selector(hover:)];
	hover.delegate = self;
	hover.allowedTouchTypes = @[@(UITouchTypeIndirectPointer)];
	[self addGestureRecognizer:hover];
	hover = [[UIHoverGestureRecognizer alloc] initWithTarget:self action:@selector(hoverPencil:)];
	hover.delegate = self;
	hover.allowedTouchTypes = @[@(UITouchTypePencil)];
	[self addGestureRecognizer:hover];
	UIPanGestureRecognizer *scroll = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(scroll:)];
	scroll.allowedScrollTypesMask = UIScrollTypeMaskAll;
	scroll.allowedTouchTypes = @[];		// Only scrolling, not dragging
	scroll.delegate = self;
	[self addGestureRecognizer:scroll];
	UIPinchGestureRecognizer *pinch = [[UIPinchGestureRecognizer alloc] initWithTarget:self action:@selector(pinch:)];
	pinch.allowedTouchTypes = @[];		// Only on a trackpad. Fingers are further down
	pinch.delegate = self;
	[self addGestureRecognizer:pinch];

	NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
	[center addObserver:self selector:@selector(letGo) name:UIApplicationWillResignActiveNotification object:nil];
	[center addObserver:self selector:@selector(isBack) name:UIApplicationDidBecomeActiveNotification object:nil];
	return self;
}

- (void)didMoveToWindow
{
	[super didMoveToWindow];
	[_link invalidate];
	_link = nil;
	if (self.window) {
		_link = [CADisplayLink displayLinkWithTarget:self selector:@selector(refresh)];
		_link.preferredFrameRateRange = CAFrameRateRangeMake(60, 60, 60);
		[_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
		[self becomeFirstResponder];
	}
}

- (void)refresh
{
	const uint32_t *pixels;
	int width = 0, height = 0;
	if (!CoreScreen(pixels, width, height))
		return;
	if (width != _width || height != _height) {
		_width = width;
		_height = height;
		[self setNeedsLayout];
	}
	// Core Animation keeps the picture, so it needs a copy
	CFDataRef data = CFDataCreate(NULL, (const UInt8 *)pixels, width * height * 4);
	CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
	static CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGImageRef image = CGImageCreate(width, height, 8, 32, width * 4, space,
		(CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, provider, NULL, false, kCGRenderingIntentDefault);
	_picture.contents = (__bridge id)image;
	CGImageRelease(image);
	CGDataProviderRelease(provider);
	CFRelease(data);
}

- (UIImage *)image
{
	return _picture.contents ? [UIImage imageWithCGImage:(__bridge CGImageRef)_picture.contents] : nil;
}

- (void)layoutSubviews
{
	[super layoutSubviews];
	if (_width == 0)
		return;
	const CGSize size = self.bounds.size;
	const CGFloat dots = self.traitCollection.displayScale;		// The iPad's pixels in a point
	CGFloat scale = MIN(size.width / _width, size.height / _height) * dots;
	// Whole multiples are sharp, so use one unless that wastes much of the screen
	const CGFloat whole = floor(scale + 0.001);
	const bool sharp = whole >= 1 && whole >= scale * 0.85;
	if (sharp)
		scale = whole;
	scale *= _zoom;
	_picture.magnificationFilter = sharp && _zoom == 1 || scale >= 3 ? kCAFilterNearest : kCAFilterLinear;
	_picture.minificationFilter = kCAFilterLinear;
	const CGFloat w = _width * scale / dots, h = _height * scale / dots;
	// No further than the screen's edges
	const CGFloat most_x = _zoom > 1 ? MAX((w - size.width) / 2, 0) : 0, most_y = _zoom > 1 ? MAX((h - size.height) / 2, 0) : 0;
	_pan = CGPointMake(MIN(MAX(_pan.x, -most_x), most_x), MIN(MAX(_pan.y, -most_y), most_y));
	_picture.frame = CGRectMake(round(((size.width - w) / 2 + _pan.x) * dots) / dots,
		round(((size.height - h) / 2 + _pan.y) * dots) / dots, w, h);
}


/*
 *  Pinching. A program that can zoom does it itself, in steps. For the others, the iPad magnifies
 *  the whole screen, and two fingers move it
 */

static const CGFloat ZOOM_STEP = 1.4, MOST_ZOOM = 8;

- (void)pinchBegan
{
	[self letGoOfPicture];			// Its keys and those for zooming don't mix
	_program_zooms = _zoom == 1 && CoreCanZoom();
	_pinched = 1;
}

- (void)pinchBy:(CGFloat)factor at:(CGPoint)p
{
	if (!(factor > 0))
		return;
	if (_program_zooms) {
		_pinched *= factor;
		for (; _pinched >= ZOOM_STEP; _pinched /= ZOOM_STEP)
			CoreZoom(true);
		for (; _pinched <= 1 / ZOOM_STEP; _pinched *= ZOOM_STEP)
			CoreZoom(false);
		return;
	}
	// What's under the fingers stays there
	const CGFloat zoom = MIN(MAX(_zoom * factor, 1), MOST_ZOOM), f = zoom / _zoom;
	const CGPoint c = CGPointMake(p.x - self.bounds.size.width / 2, p.y - self.bounds.size.height / 2);
	_pan = CGPointMake(c.x - (c.x - _pan.x) * f, c.y - (c.y - _pan.y) * f);
	_zoom = zoom;
	[self setNeedsLayout];
}

- (void)pinchEnded
{
	if (_zoom < 1.1) {				// Nearly the whole screen: all of it
		_zoom = 1;
		[self setNeedsLayout];
	}
}

- (void)panBy:(CGPoint)t
{
	_pan.x += t.x;
	_pan.y += t.y;
	[self setNeedsLayout];
}

- (void)pinch:(UIPinchGestureRecognizer *)g
{
	_pinching = g.state == UIGestureRecognizerStateBegan || g.state == UIGestureRecognizerStateChanged;
	if (g.state == UIGestureRecognizerStateBegan)
		[self pinchBegan];
	if (g.state == UIGestureRecognizerStateBegan || g.state == UIGestureRecognizerStateChanged)
		[self pinchBy:g.scale at:[g locationInView:self]];
	else
		[self pinchEnded];
	g.scale = 1;
}


/*
 *  Pointer, as a trackpad or a mouse moves it. The Pencil and fingers are further down
 */

- (void)pointAt:(CGPoint)p
{
	const CGRect r = _picture.frame;
	if (_width == 0 || r.size.width == 0)
		return;
	[self movePointer:CGPointMake((p.x - r.origin.x) * _width / r.size.width, (p.y - r.origin.y) * _height / r.size.height)];
}

- (void)movePointer:(CGPoint)p
{
	_pointer = CGPointMake(MIN(MAX(p.x, 0), _width - 1), MIN(MAX(p.y, 0), _height - 1));
	CorePointerMoved((int)_pointer.x, (int)_pointer.y);
}

- (UIPointerStyle *)pointerInteraction:(UIPointerInteraction *)i styleForRegion:(UIPointerRegion *)region
{
	return UIPointerStyle.hiddenPointerStyle;
}

- (void)hover:(UIHoverGestureRecognizer *)g
{
	if (_touch == nil && !_hand && (g.state == UIGestureRecognizerStateBegan || g.state == UIGestureRecognizerStateChanged)) {
		CorePressure(-1);
		[self pointAt:[g locationInView:self]];
	}
}

- (BOOL)gestureRecognizer:(UIGestureRecognizer *)a shouldRecognizeSimultaneouslyWithGestureRecognizer:(UIGestureRecognizer *)b
{
	return YES;
}

- (void)scroll:(UIPanGestureRecognizer *)g
{
	const CGPoint t = [g translationInView:self];
	[g setTranslation:CGPointZero inView:self];
	if (g.state == UIGestureRecognizerStateBegan) {
		_scroll = CGPointZero;
		if (!_pinching)
			[self takePicture];
	}
	if (_zoom > 1)
		[self panBy:t];
	else if (_hand)
		[self dragPictureBy:t];
	else
		[self scrollBy:t];
	if (g.state != UIGestureRecognizerStateBegan && g.state != UIGestureRecognizerStateChanged)
		[self pictureDragged:YES];
}

- (void)scrollBy:(CGPoint)t
{
	if (fabs(t.y) >= fabs(t.x))		// Not a bit of both
		_scroll.y -= t.y / 12;
	else
		_scroll.x -= t.x / 12;
	const int down = (int)_scroll.y, right = (int)_scroll.x;
	_scroll.y -= down;
	_scroll.x -= right;
	if (down || right)
		CoreScroll(down, right);
}

// The old Mac looks at its mouse 60 times a second. When the button goes down in the same
// moment as the pointer jumps to it, the click ends up where the pointer was before. So the
// button waits until the pointer is there, and stays down long enough to be seen.
static const CFTimeInterval CLICK_DELAY = 0.05;
static const CFTimeInterval PENCIL_DELAY = 0.02;	// Its pointer jumps at once (see ADBInterrupt())

/*
 *  Two fingers over a picture in Photoshop move it with the hand tool, which is there while
 *  Space is held: Space, the mouse button, moving, and all of it back again
 */

- (void)takePicture
{
	if (_hand) {					// Again, before the last one was over: go on with it
		_hands++;
		return;
	}
	if (_pressed || _zoom > 1 || !CoreCanDragPicture((int)_pointer.x, (int)_pointer.y))
		return;
	_hand = _pressed = true;
	_dragging = false;
	_button = 0;
	_clicks++;
	_hand_from = _hand_to = _pointer;
	CorePressure(-1);
	CoreKey(MAC_SPACE, true);
	const unsigned click = _clicks;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, CLICK_DELAY * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		if (self->_hand && click == self->_clicks)
			[self press];			// Sets _dragging a little later
	});
}

- (void)dragPictureBy:(CGPoint)t
{
	const CGFloat scale = _picture.frame.size.width > 0 ? _width / _picture.frame.size.width : 1;
	_hand_to.x += t.x * scale;
	_hand_to.y += t.y * scale;
	if (_dragging)
		[self movePointer:_hand_to];
}

- (void)pictureDragged:(BOOL)back		// Back: a trackpad's pointer doesn't move with two fingers
{
	if (!_hand)
		return;
	const unsigned hand = ++_hands;
	const CFTimeInterval wait = _dragging ? CLICK_DELAY : 3 * CLICK_DELAY;	// It was over quickly
	if (_dragging)
		[self movePointer:_hand_to];
	else
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * CLICK_DELAY * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			if (hand == self->_hands && self->_hand)
				[self movePointer:self->_hand_to];
		});
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, wait * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		if (hand != self->_hands || !self->_hand)
			return;
		[self letGoOfPicture];
		const unsigned click = self->_clicks;
		const CGPoint p = self->_pointer;
		if (back)					// Once Photoshop has seen the button come up
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * CLICK_DELAY * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
				if (click == self->_clicks && !self->_pressed && CGPointEqualToPoint(p, self->_pointer))
					[self movePointer:self->_hand_from];
			});
	});
}

- (void)letGoOfPicture
{
	if (!_hand)
		return;
	_hand = false;
	_hands++;
	_clicks++;
	[self releaseNow];
	if (!_keys.count(MAC_SPACE))
		CoreKey(MAC_SPACE, false);
}

// A tap close to a box in a title bar is meant for the box. In the view's points
- (BOOL)aimAtTitleBox:(CGFloat)reach
{
	const CGFloat scale = _picture.frame.size.width > 0 ? _width / _picture.frame.size.width : 1;
	int x = (int)_pointer.x, y = (int)_pointer.y;
	if (!CoreShowsArrow() || !CoreTitleBox(x, y, (int)(reach * scale)))
		return NO;
	[self movePointer:CGPointMake(x, y)];
	return YES;
}

static bool IsPencil(UITouch *t)
{
	return t.type == UITouchTypePencil;
}

- (void)press
{
	_pressed = true;
	_pressed_at = CACurrentMediaTime();
	CoreButton(_button, true);
	// A drag starts where the button went down, and catches up from there
	const unsigned click = _clicks;
	const CFTimeInterval wait = _touch && IsPencil(_touch) ? PENCIL_DELAY : CLICK_DELAY;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, wait * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		if (click != self->_clicks)
			return;
		self->_dragging = true;
		if (self->_touch)
			[self follow:self->_touch];
	});
}

- (void)follow:(UITouch *)touch
{
	if (IsPencil(touch))
		[self followPencil:touch];
	else if (touch.type == UITouchTypeDirect)
		[self followFinger:touch];
	else
		[self pointAt:[touch locationInView:self]];
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
	if (_fingers.count == 0 || IsPencil(touches.anyObject))
		[self letGoOfPicture];
	for (UITouch *t in touches)
		if (IsPencil(t)) {
			[self pencilDown:t];
			return;					// If a hand came down with it, that's not a gesture
		}
	if (touches.anyObject.type == UITouchTypeDirect) {
		[self fingersDown:touches];
		return;
	}
	if (_touch || _pressed)
		return;
	_touch = touches.anyObject;
	_dragging = false;
	_button = event.buttonMask & UIEventButtonMaskSecondary ? 1 : 0;
	CorePressure(-1);
	[self pointAt:[_touch locationInView:self]];
	const unsigned click = ++_clicks;
	const CFTimeInterval wait = _touch.type == UITouchTypeIndirectPointer ? CLICK_DELAY / 2 : CLICK_DELAY;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, wait * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		if (click == self->_clicks && !self->_pressed)
			[self press];
	});
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
	if (_touch && _gesture != HOLDING && [touches containsObject:_touch]) {
		if (_dragging)
			[self follow:_touch];
	} else if (touches.anyObject.type == UITouchTypeDirect)
		[self fingersMoved];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
	if (_touch && IsPencil(_touch) && [touches containsObject:_touch]) {
		[self pencilUp];
		return;
	}
	if (touches.anyObject.type == UITouchTypeDirect) {
		[self fingersUp:touches cancelled:NO];
		return;
	}
	if (_touch == nil || ![touches containsObject:_touch])
		return;
	if (_dragging)
		[self pointAt:[_touch locationInView:self]];
	_touch = nil;
	if (!_pressed) {
		_clicks++;					// Instead of the one that's waiting
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, CLICK_DELAY * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			[self press];
			[self releaseLater];
		});
		_pressed = true;			// No other click until then
		_pressed_at = CACurrentMediaTime();
	} else
		[self releaseLater];
}

- (void)releaseLater
{
	[self releaseAfter:MAX(0, _pressed_at + CLICK_DELAY - CACurrentMediaTime())];
}

- (void)releaseAfter:(CFTimeInterval)left
{
	const unsigned release = ++_releases;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, left * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		if (release == self->_releases)
			[self releaseNow];
	});
}

- (void)releaseNow
{
	_releases++;
	CoreButton(_button, false);
	_pressed = false;
	_released_at = CACurrentMediaTime();
	if (self.clicked)
		self.clicked(_pressed_at);
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
	if (_touch && IsPencil(_touch) && [touches containsObject:_touch]) {
		[self pencilUp];
		return;
	}
	if (touches.anyObject.type == UITouchTypeDirect) {
		[self fingersUp:touches cancelled:YES];
		return;
	}
	if (_touch == nil || ![touches containsObject:_touch])
		return;
	_touch = nil;
	_clicks++;
	if (_pressed)
		[self releaseLater];
}


/*
 *  Apple Pencil: a pen on a graphics tablet. It draws at once, and paint programs that know
 *  such tablets get its pressure
 */

static const CFTimeInterval PALM_TIME = 0.5;	// After the Pencil, a touch is probably the hand
static const CFTimeInterval PENCIL_END = 0.03;	// Programs need a few samples of the last point
static const CFTimeInterval HOVER_GAP = 0.15;
static const CFTimeInterval PENCIL_GAP = 0.04;	// The old Mac ignores a click right after another

// Where the old Mac shows its arrow, the Pencil doesn't draw. A tap often slides a little there, and
// would move icons, so they wait until the Pencil has gone further, less far once it isn't a tap any more
static const CFTimeInterval PENCIL_HOLD_TIME = 0.4;
static const CGFloat PENCIL_QUICK_DISTANCE = 18, PENCIL_DRAG_DISTANCE = 6;

static const CGFloat PENCIL_REACH = 10;			// To a box in a title bar

static const CFTimeInterval DOUBLE_TAP_TIME = 0.5;
static const CGFloat DOUBLE_TAP_DISTANCE = 25;	// The old Mac wants both clicks in nearly the same place

static CGFloat distance(CGPoint a, CGPoint b)
{
	return hypot(a.x - b.x, a.y - b.y);
}

- (void)pencilDown:(UITouch *)pencil
{
	if (_touch && _gesture != HOLDING)
		return;						// The mouse is busy
	if (_gesture != NOTHING) {		// That was the hand
		_gesture = NOTHING;
		_gestures++;
		_ring.opacity = 0;
	}
	[_fingers removeAllObjects];
	if (_pressed)					// The last stroke was short
		[self releaseNow];
	_touch = pencil;
	_button = 0;
	_dragging = false;
	_clicks++;
	_began = CACurrentMediaTime();
	_start = _anchor = [pencil preciseLocationInView:self];
	CorePressure(0);				// First, as a pen's pointer jumps at once
	[self pointAt:_start];
	_steady = CoreShowsArrow() && !CoreCanDragPicture((int)_pointer.x, (int)_pointer.y);
	_moved = !_steady;
	if (_steady && _began - _tapped_at < DOUBLE_TAP_TIME && distance(_start, _tapped) < DOUBLE_TAP_DISTANCE)
		_anchor = _tapped;
	[self pointAt:_anchor];
	if (_steady)
		[self aimAtTitleBox:PENCIL_REACH];
	[self followPencil:pencil];
	const CFTimeInterval wait = _released_at + PENCIL_GAP - CACurrentMediaTime();
	if (wait <= 0) {
		[self press];
		return;
	}
	// Right after another stroke. This one starts here all the same, and catches up
	_pressed = true;				// No other click until then
	_pressed_at = CACurrentMediaTime();
	const unsigned release = _releases;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, wait * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		if (release != self->_releases)
			return;
		[self press];
		if (self->_touch == nil)	// It was only a dot
			[self releaseLater];
	});
}

- (void)followPencil:(UITouch *)pencil
{
	// Ordinary strokes use only about a quarter of the Pencil's range
	const CGFloat most = pencil.maximumPossibleForce;
	CorePressure(most > 0 ? pow(MIN(MAX(pencil.force / most, 0), 1), 0.6) : 0.5);
	_pencil_at = CACurrentMediaTime();
	const CGPoint p = [pencil preciseLocationInView:self];
	if (!_moved && CoreShowsArrow() && distance(p, _start) < (_pencil_at - _began < PENCIL_HOLD_TIME ? PENCIL_QUICK_DISTANCE : PENCIL_DRAG_DISTANCE))
		return;						// A tap, so far
	_moved = true;
	[self pointAt:p];
}

- (void)pencilUp
{
	// The pressure stays as it was: the old Mac may still be painting the end of the stroke
	if (_dragging && _moved)
		[self pointAt:[_touch preciseLocationInView:self]];
	_pencil_at = CACurrentMediaTime();
	_tapped = _anchor;
	_tapped_at = _moved ? 0 : _pencil_at;
	_touch = nil;
	_clicks++;
	const CFTimeInterval now = CACurrentMediaTime();
	if (now >= _released_at + PENCIL_GAP)	// Otherwise pencilDown isn't done yet
		[self releaseAfter:MAX(PENCIL_END, _pressed_at + CLICK_DELAY - now)];
}

- (void)hoverPencil:(UIHoverGestureRecognizer *)g
{
	// Programs may look where the pointer is a little after a tap
	if (_touch || _pressed || CACurrentMediaTime() - _released_at < HOVER_GAP || (g.state != UIGestureRecognizerStateBegan && g.state != UIGestureRecognizerStateChanged))
		return;
	_pencil_at = CACurrentMediaTime();
	CorePressure(0);
	[self pointAt:[g locationInView:self]];
}


/*
 *  Fingers, for an iPad without a trackpad:
 *    tap: click; slide: move the pointer without clicking; hold, then slide: drag;
 *    two fingers: tap for the right button, slide to scroll or for Photoshop's hand tool,
 *    pinch to zoom
 *  The pointer goes to the finger, or if the screen works like a trackpad, only as far as the
 *  finger moves. That's better for small things, which a finger hides.
 */

static const CFTimeInterval HOLD_TIME = 0.45;
static const CGFloat FINGER_REACH = 22;			// To a box in a title bar
static const CGFloat SLIDE_DISTANCE = 8;		// A finger never stays quite still
static const CFTimeInterval QUICK_TIME = 0.25;	// A quick tap slides more
static const CGFloat QUICK_DISTANCE = 20;
static const CGFloat DRAG_DISTANCE = 10;		// What's held stays where it is until then

- (CGPoint)middleOfFingers
{
	CGPoint m = CGPointZero;
	for (UITouch *t in _fingers) {
		const CGPoint p = [t locationInView:self];
		m.x += p.x / _fingers.count;
		m.y += p.y / _fingers.count;
	}
	return m;
}

- (CGFloat)spreadOfFingers
{
	return distance([_fingers[0] locationInView:self], [_fingers[1] locationInView:self]);
}

- (void)fingersDown:(NSSet<UITouch *> *)touches
{
	if (_touch && _gesture != HOLDING)
		return;						// The mouse is busy
	if (CACurrentMediaTime() - _pencil_at < PALM_TIME)
		return;
	CorePressure(-1);
	[_fingers addObjectsFromArray:touches.allObjects];
	if (_gesture == NOTHING && _fingers.count == touches.count) {
		_gesture = WAITING;
		_began = CACurrentMediaTime();
		_start = _last = _anchor = [_fingers[0] locationInView:self];
		if (_began - _tapped_at < DOUBLE_TAP_TIME && distance(_start, _tapped) < DOUBLE_TAP_DISTANCE)
			_anchor = _tapped;
		if (!TouchIsTrackpad())
			[self pointAt:_anchor];
		const unsigned gesture = ++_gestures;
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, HOLD_TIME * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			if (gesture == self->_gestures && self->_gesture == WAITING)
				[self hold];
		});
	}
	if (_fingers.count == 2 && (_gesture == WAITING || _gesture == POINTING)) {
		_gesture = TWO;
		_start = _last = [self middleOfFingers];
		_spread = [self spreadOfFingers];
		_scroll = CGPointZero;
	}
}

- (void)hold
{
	if (_pressed)
		return;
	_gesture = HOLDING;
	_touch = _fingers[0];
	_button = 0;
	_dragging = false;
	_clicks++;
	[self press];
	_held = _last = [_touch locationInView:self];
	_moved = false;
	_ring.position = _last;
	_ring.opacity = 1;
}

- (void)followFinger:(UITouch *)finger
{
	const CGPoint p = [finger locationInView:self], d = CGPointMake(p.x - _last.x, p.y - _last.y);
	if (_gesture == HOLDING && !_moved && distance(p, _held) < DRAG_DISTANCE)
		return;
	_moved = true;
	_last = p;
	if (_gesture == HOLDING)
		_ring.position = p;
	if (!TouchIsTrackpad())
		[self pointAt:CGPointMake(_anchor.x + p.x - _start.x, _anchor.y + p.y - _start.y)];
	else if (_picture.frame.size.width > 0) {
		// Slow is precise, quick goes far
		const CGFloat speed = MIN(MAX(hypot(d.x, d.y) / 4, 1), 3) * _width / _picture.frame.size.width;
		[self movePointer:CGPointMake(_pointer.x + d.x * speed, _pointer.y + d.y * speed)];
		if (_zoom > 1) {			// Magnified: keep it in sight
			const CGRect r = _picture.frame, seen = CGRectInset(self.bounds, 40, 40);
			const CGFloat x = r.origin.x + _pointer.x * r.size.width / _width, y = r.origin.y + _pointer.y * r.size.height / _height;
			[self panBy:CGPointMake(MIN(MAX(x, CGRectGetMinX(seen)), CGRectGetMaxX(seen)) - x,
				MIN(MAX(y, CGRectGetMinY(seen)), CGRectGetMaxY(seen)) - y)];
		}
	}
}

- (void)fingersMoved
{
	switch (_gesture) {
		case WAITING: {
			const BOOL quick = CACurrentMediaTime() - _began < QUICK_TIME;
			if (distance([_fingers[0] locationInView:self], _start) < (quick ? QUICK_DISTANCE : SLIDE_DISTANCE))
				break;
			_gesture = POINTING;
		}
			// fall through
		case POINTING:
			[self followFinger:_fingers[0]];
			break;
		case HOLDING:
			if (_dragging && _touch)
				[self followFinger:_touch];
			break;
		case TWO:
		case SCROLLING:
		case PINCHING: {
			if (_fingers.count != 2)
				break;
			const CGPoint m = [self middleOfFingers];
			const CGFloat spread = MAX([self spreadOfFingers], 1);
			if (_gesture == TWO) {
				const CGFloat pinched = fabs(spread - _spread), slid = distance(m, _start);
				if (pinched >= 2 * SLIDE_DISTANCE && pinched > slid) {
					_gesture = PINCHING;
					_spread = spread;
					[self pinchBegan];
				} else if (slid >= SLIDE_DISTANCE && slid > pinched) {
					_gesture = SCROLLING;
					[self takePicture];
				} else
					break;
			}
			const CGPoint d = CGPointMake(m.x - _last.x, m.y - _last.y);
			_last = m;
			if (_zoom > 1)
				[self panBy:d];
			else if (_gesture == SCROLLING && _hand)
				[self dragPictureBy:d];
			else if (_gesture == SCROLLING)
				[self scrollBy:d];
			if (_gesture == PINCHING) {
				[self pinchBy:spread / MAX(_spread, 1) at:m];
				_spread = spread;
			}
			break;
		}
		case NOTHING:
			break;
	}
}

- (void)fingersUp:(NSSet<UITouch *> *)touches cancelled:(BOOL)cancelled
{
	const BOOL held = _gesture == HOLDING && [touches containsObject:_touch];
	if (_gesture == PINCHING)
		[self pinchEnded];
	if (_gesture == SCROLLING && _fingers.count == 2)
		[self pictureDragged:NO];
	if (held) {
		if (_dragging && !cancelled)
			[self followFinger:_touch];
		_touch = nil;
		_clicks++;
		_ring.opacity = 0;
		[self releaseLater];
	}
	[_fingers removeObjectsInArray:touches.allObjects];
	if (_fingers.count > 0)
		return;						// What's left of a gesture does nothing more
	const CFTimeInterval now = CACurrentMediaTime();
	if (!cancelled && _gesture == WAITING) {
		_tapped = _anchor;
		_tapped_at = now;
		// Not before this, as holding there drags the window
		const BOOL aimed = !TouchIsTrackpad() && [self aimAtTitleBox:FINGER_REACH];
		[self click:0 at:(aimed ? now : _began) + CLICK_DELAY];
	} else if (!cancelled && _gesture == TWO && now - _began < 0.5)
		[self click:1 at:_began + CLICK_DELAY];
	_gesture = NOTHING;
}

- (void)click:(int)button at:(CFTimeInterval)when
{
	const CFTimeInterval wait = MAX(when, _released_at + PENCIL_GAP) - CACurrentMediaTime();
	if (wait > 0 || _pressed) {		// The pointer isn't there yet, or the last click isn't over
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, MAX(wait, 0.01) * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			[self click:button at:when];
		});
		return;
	}
	_button = button;
	_clicks++;
	[self press];
	[self releaseLater];
}


/*
 *  Keyboard
 */

- (BOOL)canBecomeFirstResponder
{
	return YES;
}

- (void)key:(UIKey *)key down:(BOOL)down
{
	KeyLog(down ? "UIKit down" : "UIKit up", (int)key.keyCode, (long)key.modifierFlags);
	// Caps Lock locks in the old Mac's keyboard, so what counts is its light
	const bool caps = key.modifierFlags & UIKeyModifierAlphaShift;
	if (caps != _caps) {
		_caps = caps;
		CoreKey(MAC_CAPS_LOCK, caps);
	}
	const int code = mac_key(key.keyCode);
	if (code < 0)
		return;
	if (down) {
		_told_at[(int)key.keyCode] = CACurrentMediaTime();
		if (!is_modifier_usage((int)key.keyCode))
			[self addModifiers:key.modifierFlags];
	}
	[self code:code down:down];
	if (!down && !is_modifier_usage((int)key.keyCode))
		[self removeModifiers];
}

// iPadOS keeps Command-A, C, V and others for itself, even without an Edit menu, and the view doesn't
// see the key at all. So these say that they're ours. The rest comes as presses, like all other keys
- (NSArray<UIKeyCommand *> *)keyCommands
{
	static NSArray<UIKeyCommand *> *commands;
	if (commands == nil) {
		NSMutableArray *a = [NSMutableArray array];
		auto add = [a](NSString *keys, UIKeyModifierFlags flags) {
			for (NSUInteger i = 0; i < keys.length; i++) {
				UIKeyCommand *c = [UIKeyCommand keyCommandWithInput:[keys substringWithRange:NSMakeRange(i, 1)] modifierFlags:flags action:@selector(shortcut:)];
				c.wantsPriorityOverSystemBehavior = YES;
				[a addObject:c];
			}
		};
		add(@"acvxzbiufgnopsqm,", UIKeyModifierCommand);
		add(@"acvxzfgnops", UIKeyModifierCommand | UIKeyModifierShift);
		add(@"acvxzfgnops", UIKeyModifierCommand | UIKeyModifierAlternate);
		commands = a;
	}
	return commands;
}

- (void)shortcut:(UIKeyCommand *)command
{
	const unichar c = [command.input characterAtIndex:0];
	[self tap:c == ',' ? 0x36 : 0x04 + c - 'a' flags:command.modifierFlags];
}

// In case iPadOS uses its own names for them all the same
- (void)selectAll:(id)sender { [self tap:0x04 flags:UIKeyModifierCommand]; }
- (void)copy:(id)sender { [self tap:0x06 flags:UIKeyModifierCommand]; }
- (void)paste:(id)sender { [self tap:0x19 flags:UIKeyModifierCommand]; }
- (void)cut:(id)sender { [self tap:0x1b flags:UIKeyModifierCommand]; }

- (BOOL)canPerformAction:(SEL)action withSender:(id)sender
{
	return action == @selector(selectAll:) || action == @selector(copy:) || action == @selector(paste:) || action == @selector(cut:) ||
		[super canPerformAction:action withSender:sender];
}

- (UIEditingInteractionConfiguration)editingInteractionConfiguration
{
	return UIEditingInteractionConfigurationNone;	// No undo or paste with three fingers
}

// A key whose own events don't come. USB code
- (void)tap:(int)usage flags:(UIKeyModifierFlags)flags
{
	KeyLog("shortcut", usage, (long)flags);
	const auto told = _told_at.find(usage);
	if (told != _told_at.end() && told->second > CACurrentMediaTime() - 0.1)
		return;							// It did come
	const int code = mac_key((UIKeyboardHIDUsage)usage);
	[self addModifiers:flags];
	[self code:code down:YES];
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 0.05 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		[self code:code down:NO];
		[self removeModifiers];
	});
}

// Those that the old Mac doesn't know about yet: iPadOS takes Command back when it shows its shortcuts
- (void)addModifiers:(UIKeyModifierFlags)flags
{
	for (const auto &m : {std::make_pair(UIKeyModifierCommand, 0x37), std::make_pair(UIKeyModifierAlternate, 0x3a),
						  std::make_pair(UIKeyModifierControl, 0x36), std::make_pair(UIKeyModifierShift, 0x38)})
		if ((flags & m.first) && !_keys.count(m.second)) {
			[self code:m.second down:YES];
			_added.insert(m.second);
		}
}

- (void)removeModifiers
{
	for (int m : _added)
		[self code:m down:NO];
	_added.clear();
}

- (void)isBack
{
	CoreClipboard();
}

// From the iPad's keyboard or the one on the screen
- (void)code:(int)code down:(BOOL)down
{
	if (code == MAC_CAPS_LOCK) {
		_caps = down;
		CoreKey(code, down);
	} else if (!down) {
		if (_keys.erase(code))
			CoreKey(code, false);
	} else if (!(code == MAC_ESCAPE && CoreCancelMenu()) && _keys.insert(code).second)
		CoreKey(code, true);
}

- (void)pressesBegan:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event
{
	for (UIPress *p in presses)
		if (p.key)
			[self key:p.key down:YES];
}

- (void)pressesEnded:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event
{
	for (UIPress *p in presses)
		if (p.key)
			[self key:p.key down:NO];
}

- (void)pressesCancelled:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event
{
	[self pressesEnded:presses withEvent:event];
}

// The app is no longer in front: the iPad won't say when the keys come up
- (void)letGo
{
	for (int code : _keys)
		CoreKey(code, false);
	_keys.clear();
	_added.clear();
	if (self.allKeysUp)
		self.allKeysUp();
}

@end


/*
 *  Around the screen
 */

@implementation ScreenViewController {
	ScreenView *_screen;
	UIView *_header;
	UIButton *_keyboard_button;
	BOOL _ending;
	KeyboardView *_keyboard;
	NSLayoutConstraint *_keyboard_height, *_keyboard_hidden;
}

- (void)loadView
{
	self.view = [UIView new];
	_screen = [ScreenView new];
	self.view.backgroundColor = UIColor.blackColor;
	[self.view addSubview:_screen];
	_header = [UIView new];
	_header.translatesAutoresizingMaskIntoConstraints = NO;
	[self.view addSubview:_header];

	// The keyboard comes up from below. The old Mac's screen gets the rest
	_keyboard = [KeyboardView new];
	[self.view addSubview:_keyboard];
	_screen.translatesAutoresizingMaskIntoConstraints = _keyboard.translatesAutoresizingMaskIntoConstraints = NO;
	_keyboard_height = [_keyboard.heightAnchor constraintEqualToConstant:300];
	_keyboard_hidden = [_keyboard.topAnchor constraintEqualToAnchor:self.view.bottomAnchor];
	NSLayoutConstraint *shown = [_keyboard.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor];
	shown.priority = UILayoutPriorityDefaultHigh;
	[NSLayoutConstraint activateConstraints:@[
		[_header.topAnchor constraintEqualToAnchor:self.view.topAnchor],
		[_header.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
		[_header.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
		[_header.heightAnchor constraintEqualToConstant:HEADER_HEIGHT],
		[_screen.topAnchor constraintEqualToAnchor:_header.bottomAnchor],
		[_screen.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
		[_screen.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
		[_screen.bottomAnchor constraintEqualToAnchor:_keyboard.topAnchor],
		[_keyboard.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
		[_keyboard.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
		_keyboard_height, _keyboard_hidden, shown]];
	_keyboard.hidden = YES;

	__weak ScreenViewController *weak = self;
	__weak KeyboardView *keyboard = _keyboard;
	__weak ScreenView *screen = _screen;
	_keyboard.key = ^(int code, BOOL down) { [screen code:code down:down]; };
	_keyboard.hide = ^{ [weak toggleKeyboard]; };
	_screen.clicked = ^(CFTimeInterval pressed_at) { [keyboard usedAt:pressed_at]; };
	_screen.allKeysUp = ^{ [keyboard reset]; };
}

- (void)viewDidLoad
{
	[super viewDidLoad];
	UIApplication.sharedApplication.idleTimerDisabled = YES;

	[self fillHeader];
	for (NSNotificationName n in @[GCKeyboardDidConnectNotification, GCKeyboardDidDisconnectNotification])
		[NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookForKeyboard) name:n object:nil];
	[self lookForKeyboard];
}

/*
 *  The bar above the old Mac's screen has everything that belongs to the iPad
 */

const CGFloat HEADER_HEIGHT = 32;

- (void)fillHeader
{
	UIColor *ink = [UIColor colorWithRed:0.20 green:0.18 blue:0.15 alpha:1];
	_header.backgroundColor = [UIColor colorWithRed:0.89 green:0.86 blue:0.79 alpha:1];
	__weak ScreenViewController *weak = self;
	auto item = [](NSString *title, NSString *image, void (^block)(void)) {
		return [UIAction actionWithTitle:title image:image ? [UIImage systemImageNamed:image] : nil identifier:nil handler:^(UIAction *) { block(); }];
	};
	auto button = [ink](NSString *title, NSString *image, bool bold) {
		UIButtonConfiguration *c = UIButtonConfiguration.plainButtonConfiguration;
		c.attributedTitle = title ? [[NSAttributedString alloc] initWithString:title attributes:@{
			NSFontAttributeName: [UIFont systemFontOfSize:14 weight:bold ? UIFontWeightBold : UIFontWeightMedium]}] : nil;
		c.image = image ? [UIImage systemImageNamed:image withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:13]] : nil;
		c.imagePadding = 5;
		c.baseForegroundColor = ink;
		c.contentInsets = NSDirectionalEdgeInsetsMake(0, 10, 0, 10);
		return [UIButton buttonWithConfiguration:c primaryAction:nil];
	};
	auto menu = [&](NSString *title, bool bold, NSArray<UIMenuElement *> *items) {
		UIButton *b = button(title, nil, bold);
		b.menu = [UIMenu menuWithChildren:items];
		b.showsMenuAsPrimaryAction = YES;
		b.preferredMenuElementOrder = UIContextMenuConfigurationElementOrderFixed;
		return b;
	};

	UIAction *off = item(@"Turn Off…", @"bolt.slash", ^{ [weak turnOff]; });
	off.attributes = UIMenuElementAttributesDestructive;
	// Made anew each time it opens, for the check marks
	UIDeferredMenuElement *input = [UIDeferredMenuElement elementWithUncachedProvider:^(void (^done)(NSArray<UIMenuElement *> *)) {
		ScreenViewController *me = weak;
		UIAction *keyboard = item(@"On-Screen Keyboard", @"keyboard", ^{ [weak toggleKeyboard]; });
		keyboard.state = me && !me->_keyboard.hidden ? UIMenuElementStateOn : UIMenuElementStateOff;
		UIAction *trackpad = item(@"Touch Works Like a Trackpad", @"hand.point.up.left", ^{ [weak toggleTrackpad]; });
		trackpad.state = TouchIsTrackpad() ? UIMenuElementStateOn : UIMenuElementStateOff;
		done(@[keyboard, trackpad, [UIMenu menuWithTitle:@"" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:@[
			item(@"Send Command-Q", @"command", ^{ [weak sendQuit]; })]]]);
	}];
	UIDeferredMenuElement *disks = [UIDeferredMenuElement elementWithUncachedProvider:^(void (^done)(NSArray<UIMenuElement *> *)) {
		Machine *m = Machine.running;
		NSMutableArray *insert = [NSMutableArray array], *eject = [NSMutableArray array];
		for (NSString *d in m.disksToInsert)
			[insert addObject:item(d, [Machine isCD:d] ? @"opticaldisc" : @"internaldrive", ^{ [m insertDisk:d]; })];
		for (const CoreDisk &d : CoreDisks()) {
			if (!d.can_eject)
				continue;
			NSString *path = @(d.path.c_str());
			NSString *name = [[NSString alloc] initWithBytes:d.name.data() length:d.name.size() encoding:NSMacOSRomanStringEncoding];
			UIAction *a = item([NSString stringWithFormat:@"Eject “%@”", name], @"eject", ^{ CoreEjectDisk(path.fileSystemRepresentation); });
			a.subtitle = path.lastPathComponent;	// Many disks have the same name
			[eject addObject:a];
		}
		if (insert.count == 0) {
			UIAction *none = item(eject.count ? @"All Disk Images Are In" : @"No Other Disk Images", nil, ^{});
			none.attributes = UIMenuElementAttributesDisabled;
			[insert addObject:none];
		}
		done(@[[UIMenu menuWithTitle:@"Insert" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:insert],
			[UIMenu menuWithTitle:@"" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:eject],
			[UIMenu menuWithTitle:@"" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:@[
				item(@"Manage Disks…", @"externaldrive.badge.gearshape", ^{ [weak showDisks]; })]]]);
	}];
	UIStackView *left = [[UIStackView alloc] initWithArrangedSubviews:@[
		menu(@"Beige Box", true, @[
			item(@"Sleep and Show All Old Macs", @"square.grid.2x2", ^{ [weak putToSleep]; }),
			item(@"Shut Down…", @"power", ^{ [weak shutDown]; }),
			off]),
		menu(@"Disks", false, @[disks]),
		menu(@"MIDI", false, @[
			item(@"MIDI Connections…", @"pianokeys", ^{ [weak showMIDI]; }),
			item(@"Stop All MIDI Notes", @"speaker.slash", ^{ [weak stopNotes]; })]),
		menu(@"Input", false, @[input])]];

	// Without a real keyboard, the one on the screen has its own button
	_keyboard_button = button(nil, @"keyboard", false);
	_keyboard_button.accessibilityLabel = @"On-Screen Keyboard";
	[_keyboard_button addAction:[UIAction actionWithHandler:^(UIAction *) { [weak toggleKeyboard]; }] forControlEvents:UIControlEventTouchUpInside];
	UIButton *sleep = button(@"Sleep", @"moon.fill", false);
	[sleep addAction:[UIAction actionWithHandler:^(UIAction *) { [weak putToSleep]; }] forControlEvents:UIControlEventTouchUpInside];
	UIStackView *right = [[UIStackView alloc] initWithArrangedSubviews:@[_keyboard_button, sleep]];

	UILabel *name = [UILabel new];
	name.text = Machine.running.name;
	name.font = [UIFont systemFontOfSize:14 weight:UIFontWeightMedium];
	name.textColor = [ink colorWithAlphaComponent:0.6];
	UIView *line = [UIView new];
	line.backgroundColor = [ink colorWithAlphaComponent:0.5];
	for (UIView *v in @[left, right, name, line]) {
		v.translatesAutoresizingMaskIntoConstraints = NO;
		[_header addSubview:v];
	}
	[name setContentCompressionResistancePriority:UILayoutPriorityDefaultLow forAxis:UILayoutConstraintAxisHorizontal];
	NSLayoutConstraint *middle = [name.centerXAnchor constraintEqualToAnchor:_header.centerXAnchor];
	middle.priority = UILayoutPriorityDefaultHigh;
	[NSLayoutConstraint activateConstraints:@[		// The iPad's corners are round
		[left.leadingAnchor constraintEqualToAnchor:_header.leadingAnchor constant:14],
		[left.topAnchor constraintEqualToAnchor:_header.topAnchor],
		[left.bottomAnchor constraintEqualToAnchor:_header.bottomAnchor],
		[right.trailingAnchor constraintEqualToAnchor:_header.trailingAnchor constant:-14],
		[right.topAnchor constraintEqualToAnchor:_header.topAnchor],
		[right.bottomAnchor constraintEqualToAnchor:_header.bottomAnchor],
		middle,
		[name.centerYAnchor constraintEqualToAnchor:_header.centerYAnchor],
		[name.leadingAnchor constraintGreaterThanOrEqualToAnchor:left.trailingAnchor constant:8],
		[name.trailingAnchor constraintLessThanOrEqualToAnchor:right.leadingAnchor constant:-8],
		[line.leadingAnchor constraintEqualToAnchor:_header.leadingAnchor],
		[line.trailingAnchor constraintEqualToAnchor:_header.trailingAnchor],
		[line.bottomAnchor constraintEqualToAnchor:_header.bottomAnchor],
		[line.heightAnchor constraintEqualToConstant:0.5]]];
}

- (void)lookForKeyboard
{
	dispatch_async(dispatch_get_main_queue(), ^{
		self->_keyboard_button.hidden = GCKeyboard.coalescedKeyboard != nil || !self->_keyboard.hidden;
	});
}

- (void)viewDidLayoutSubviews
{
	[super viewDidLayoutSubviews];
	const CGSize size = self.view.bounds.size;
	const CGFloat row = MIN(MAX(size.width / 15 * 0.75, 44), 60);
	_keyboard_height.constant = 5 * row + self.view.safeAreaInsets.bottom;
}

- (void)toggleKeyboard
{
	const BOOL show = _keyboard.hidden;
	[_screen letGo];
	_keyboard.hidden = !show;
	_keyboard_hidden.active = !show;
	[self lookForKeyboard];
}

- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeAll; }

- (void)showDisks { [self showSheet:[[DisksViewController alloc] initWithMachine:Machine.running]]; }
- (void)showMIDI { [self showSheet:[MIDIViewController new]]; }

- (void)showSheet:(UIViewController *)c
{
	UINavigationController *n = [[UINavigationController alloc] initWithRootViewController:c];
	n.modalPresentationStyle = UIModalPresentationFormSheet;
	[_screen letGo];
	[self presentViewController:n animated:YES completion:nil];
}

- (void)toggleTrackpad
{
	[NSUserDefaults.standardUserDefaults setBool:!TouchIsTrackpad() forKey:TRACKPAD_KEY];
}

// iPadOS keeps Command-Q for itself and quits Beige Box, and some HyperCard stacks have no menu to quit from
- (void)sendQuit
{
	[_screen tap:0x14 flags:UIKeyModifierCommand];
}

- (void)validateCommand:(UICommand *)command
{
	[super validateCommand:command];
	if (command.action == @selector(toggleKeyboard))
		command.state = _keyboard.hidden ? UIMenuElementStateOff : UIMenuElementStateOn;
	if (command.action == @selector(toggleTrackpad))
		command.state = TouchIsTrackpad() ? UIMenuElementStateOn : UIMenuElementStateOff;
}

- (void)stopNotes
{
	MIDIPanic();
}

- (void)keepPicture
{
	Machine.running.picture = _screen.image;
}

// The old Mac goes into a file. When it's done, AppMacEnded() brings back the launcher
- (void)putToSleep
{
	if (_ending)
		return;
	_ending = YES;
	[_screen letGo];
	MIDIPanic();
	[self keepPicture];
	CoreSleep();
	__weak ScreenViewController *weak = self;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		if (weak.view.window && CoreCancelSleep())
			[weak sleepFailed:@"It's in the middle of something. Close menus and dialogs in it, and try again."];
	});
}

- (void)sleepFailed:(NSString *)why
{
	_ending = NO;
	ShowAlert(@"The old Mac can't sleep now", why);
}

// The power key: the old Mac asks whether to shut down
- (void)shutDown
{
	CoreKey(MAC_POWER, true);
	CoreKey(MAC_POWER, false);
}

- (void)turnOff
{
	__weak ScreenViewController *weak = self;
	UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Turn off the old Mac?"
		message:@"What you haven't saved in it is lost, and its disk may be damaged. Only do this if it doesn't react any more."
		preferredStyle:UIAlertControllerStyleAlert];
	[a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
	[a addAction:[UIAlertAction actionWithTitle:@"Turn Off" style:UIAlertActionStyleDestructive handler:^(UIAlertAction *) {
		MIDIPanic();
		CoreTurnOff();
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			if (weak.view.window)
				exit(0);			// It doesn't even react to that
		});
	}]];
	[_screen letGo];
	[self presentViewController:a animated:YES completion:nil];
}

- (void)viewDidAppear:(BOOL)animated
{
	[super viewDidAppear:animated];
	[_screen becomeFirstResponder];
}

- (void)dismissViewControllerAnimated:(BOOL)animated completion:(void (^)(void))completion
{
	ScreenView *screen = _screen;
	[super dismissViewControllerAnimated:animated completion:^{
		[screen becomeFirstResponder];
		if (completion)
			completion();
	}];
}

@end
