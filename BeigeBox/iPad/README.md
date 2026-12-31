# Beige Box for iPad

68K Macs (Basilisk II) and Power Macs (SheepShaver) on iPadOS 17 or later, with keyboard, trackpad, touch or Apple Pencil,
sound, a shared folder, and both serial ports as Core MIDI ports.

## Build

1. You need Xcode, [XcodeGen](https://github.com/yonaskolb/XcodeGen), and the source
   archives of GMP and MPFR in one folder.
2. `./prepare.sh <folder with the archives>` builds the two libraries and makes
   `Beige Box.xcodeproj`. Without the folder it only makes the project again.
3. For an iPad, put your signing team into `Signing.xcconfig` next to this file
   (`DEVELOPMENT_TEAM = XXXXXXXXXX`; Git ignores it). Then choose your iPad in Xcode and run.

Beige Box doesn't come with a ROM or a disk. Copy your own to its folder in the Files app, or
choose them in an old Mac's settings, which copies them there.

The ROM decides what kind of Mac an old Mac is: a 68K one (512 KB or 1 MB, tested with a Quadra 650's), or a
Power Mac (4 MB, tested with a Power Macintosh 6500's and Mac OS 8.6). A disk usually only starts up one of them.

## Disks

"Disks…" next to an old Mac, or "Manage Disks…" in the Disks menu while it runs, shows all disk images:

- Browse for Disk Images opens the iPad's file browser, and moves or copies what you choose into
  Beige Box's folder. Images in other folders there, such as Shared, are at the end of the list.
- The switch says whether this old Mac mounts the disk each time it starts up.
- ••• has the rest: insert or eject it now, start up from it, make it larger, or delete it. That's for
  good, and doesn't work while an old Mac uses the disk or sleeps with it.

Disk images can be plain ones (`.img`, `.dsk`, `.hfv`, `.iso`, `.toast` and others), or compressed ones
from Mac OS X (`.dmg`), which the old Mac can only read. While it runs, the Disks menu in the bar at the top inserts new ones and ejects those that you're done with.
Take images out of archives (`.sit`) first.

CDs can be `.bin` files, too, without the `.cue` file. Their music tracks don't play yet. A `.bin` that
isn't a CD is often a program in MacBinary format: put it into the Shared folder and open it there with
StuffIt Expander.

A disk that is too small can get larger: tap ••• next to it, then Make Larger. Its
files stay the same. This is for disks in the Mac OS Standard format (HFS) without partitions, and
the iPad needs free space for the old and the new disk while it works.

## Several old Macs, and sleep

The first screen shows your old Macs. Tap one to start it; + makes another. Each has its own name,
memory, disks and MIDI connections. One runs at a time.

The bar above the old Mac's screen belongs to the iPad: Beige Box, MIDI and Input menus, the
on-screen keyboard, and Sleep. Sleep keeps everything as it is, open programs included, and goes
back to your old Macs. Tap it there to go on, even after the iPad has restarted.

- Beige Box also remembers the old Mac when you leave the app, because iPadOS may end it later.
- An old Mac only wakes up if its disks haven't changed since. Otherwise it starts up as usual. Two
  old Macs can share a disk, but the second can't start while the first is asleep.
- Network connections don't survive sleep; programs have to connect again.
- A new version of Beige Box may not be able to wake an old Mac that an older one put to sleep.
  Shut it down before you update.

## Without a trackpad

- Tap to click, tap twice to double-click.
- A tap near the close box, zoom box or collapse box of the window in front counts as a tap on it, also
  with the Pencil.
- Slide to move the pointer without clicking.
- Hold until the blue ring appears, then slide to drag. A small slide doesn't move anything yet, so
  icons stay where they are when you tap twice.
- Tap with two fingers for the right mouse button, slide with two to scroll.
- "Touch Works Like a Trackpad" in the Input menu moves the pointer from where it is instead of
  putting it under your finger, for small things. A tap then clicks where the pointer is.
- The keyboard button (or "On-Screen Keyboard" in the Input menu) shows a Mac keyboard. Shift, Control,
  Option and Command stay down for the next key or click; tap one twice to lock it.
- Command-Q on a real keyboard quits Beige Box, because iPadOS keeps it for itself. "Send Command-Q"
  in the Input menu quits the old Mac's program instead.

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
server to set.

Beige Box's web proxy fetches today's web sites for the old Mac's browser and makes them simple
enough for it. Set the browser's HTTP proxy to 10.0.2.2, port 8765, or its automatic proxy
configuration to `http://10.0.2.2:8765/proxy.pac`. Then `http://beigebox.local/` is a start page.

## Copy and paste

Text you copy on the iPad can be pasted in the old Mac, and the other way around. When you
come back to Beige Box with new text from another app, iPadOS asks whether it may paste. To stop the
question, set "Paste from Other Apps" to Allow for Beige Box in the iPad's Settings. Characters the
old Mac doesn't have, such as emoji, turn into question marks.

## Apple Pencil

The Pencil draws at once, without the wait a finger needs, and a hand on the screen is ignored
while you draw. Where the old Mac shows its arrow, a tap may slide a little, too. The old Mac sees a pen on a Wacom tablet, so paint programs that know those get
its pressure: in Photoshop 4.0, choose what it changes under "Stylus Pressure" in the
Paintbrush Options. Programs that only know a mouse, such as MacPaint, just see a mouse.

## How it works

- `BasiliskII/src/iOS` has the host's side: memory, disk images, screen, sound.
  `ios_core.h` is all the app sees of it. There's no SDL.
- Basilisk II and SheepShaver (`SheepShaver/src/iOS`) are each in a framework of their own, because most
  of their functions have the same names. `engine_ios.h` lists what the app calls in them, and
  `App/Engine.mm` passes those calls on to the one that the old Mac needs. A new function for the app
  has to go into that list.
- The old Mac runs in its own thread; UIKit has the main one. The CPU is interpreted,
  because iPadOS doesn't let apps make code while they run.
- iPadOS only lets an app make MIDI ports if it has the `audio` background mode.
- `BasiliskII/src/tablet.cpp` is the tablet: a `.Wacom` driver with the few fields that
  Photoshop 4.0 reads. Nothing in it is Wacom's. Other programs may want more of them.
- The emulator was made to start once. So that another old Mac can start in the same process,
  `config.h` puts its variables into sections of their own, and `main_ios.cpp` puts their first
  values back.
- For sleep, each part has a function that saves and loads its variables (`saved_state.h`). If you
  add a variable the old Mac depends on, such as the address of a routine you patched, add it there
  and raise `SLEEP_VERSION` in `sleep_ios.cpp`, or for the Power Mac `STATE_VERSION` in SheepShaver's
  `main_ios.cpp`.
- The web proxy is the Mac version's, `BeigeBox/Proxy/Proxy.swift`.

Not there yet: pictures on the clipboard, a CD drive that was tested, printing.
