# Beige Box for iPad

A first version: one 68K Mac (Basilisk II) on iPadOS 17 or later, with keyboard,
trackpad, touch or Apple Pencil, sound, a shared folder, and both serial ports as Core MIDI ports.

## Build

1. You need Xcode, [XcodeGen](https://github.com/yonaskolb/XcodeGen), and the source
   archives of GMP and MPFR in one folder.
2. `./prepare.sh <folder with the archives>` builds the two libraries and makes
   `Beige Box.xcodeproj`. Without the folder it only makes the project again.
3. For an iPad, put your signing team into `Signing.xcconfig` next to this file
   (`DEVELOPMENT_TEAM = XXXXXXXXXX`; Git ignores it). Then choose your iPad in Xcode and run.

Beige Box doesn't come with a ROM or a disk. Copy your own to its folder in the Files app, or
choose them on the start screen, which copies them there.

## Without a trackpad

- Tap to click, tap twice to double-click.
- Slide to move the pointer without clicking.
- Hold until the blue ring appears, then slide to drag.
- Tap with two fingers for the right mouse button, slide with two to scroll.
- "Touch Works Like a Trackpad" in the ... menu moves the pointer from where it is instead of
  putting it under your finger, for small things. A tap then clicks where the pointer is.
- The keyboard button (or "On-Screen Keyboard" in the ... menu) shows a Mac keyboard. Shift, Control,
  Option and Command stay down for the next key or click; tap one twice to lock it.

## Pinch to zoom

With two fingers on the screen or on a trackpad:

- If the program in front has commands to zoom in and out with the keys + and - in its menus, as
  Photoshop does, pinching presses those keys. In Photoshop it holds Option, too, which keeps the
  window at its size.
- In other programs, the iPad magnifies the old Mac's screen. Two fingers then move it instead of
  scrolling. Pinch until all of it is there again to go back.

In Photoshop, two fingers over a picture move it with the hand tool instead of scrolling, on the
screen as well as on a trackpad. Over the palettes and in other programs they scroll.

## Network

The old Mac has an Ethernet port that leads to whatever network the iPad is on. In its TCP/IP control
panel, choose Ethernet and "Using DHCP Server". The iPad looks up names for it, so there's no DNS
server to set. The Mac version's web proxy (10.0.2.2, port 8765) isn't here yet: turn it off in the
old Mac's browser, which can then open sites that still work without https.

## Apple Pencil

The Pencil draws at once, without the wait a finger needs, and a hand on the screen is ignored
while you draw. The old Mac sees a pen on a Wacom tablet, so paint programs that know those get
its pressure: in Photoshop 4.0, choose what it changes under "Stylus Pressure" in the
Paintbrush Options. Programs that only know a mouse, such as MacPaint, just see a mouse.

## How it works

- `BasiliskII/src/iOS` has the host's side: memory, disk images, screen, sound.
  `ios_core.h` is all the app sees of it. There's no SDL.
- The old Mac runs in its own thread; UIKit has the main one. The CPU is interpreted,
  because iPadOS doesn't let apps make code while they run.
- iPadOS only lets an app make MIDI ports if it has the `audio` background mode.
- `BasiliskII/src/tablet.cpp` is the tablet: a `.Wacom` driver with the few fields that
  Photoshop 4.0 reads. Nothing in it is Wacom's. Other programs may want more of them.
- An old Mac can't start twice in one process, so the app ends after it shuts down.

Not there yet: clipboard, a CD drive that was tested, printing, Power Macs.
