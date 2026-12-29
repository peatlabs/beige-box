/*
 *  serial_link_ios.cpp - iPadOS has no serial devices: the ports carry MIDI, or nothing
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#define BEIGEBOX_KEEPS_VARIABLES
#include "sysdeps.h"
#include "serial_link.h"

SerialLink *SerialPortLink[2] = {NULL, NULL};

std::vector<SerialAdapter> SerialAdapters(void) { return std::vector<SerialAdapter>(); }
SerialLink *SerialLinkCreate(const char *) { return NULL; }
void SerialLinkDestroy(SerialLink *) {}
int SerialLinkOpen(SerialLink *) { return -1; }
void SerialLinkClose(SerialLink *) {}
bool SerialLinkClaim(SerialLink *) { return false; }
bool SerialLinkChipActive(SerialLink *) { return false; }
ssize_t SerialLinkWrite(SerialLink *, int, const void *, size_t, bool) { return -1; }
void SerialLinkDidRead(SerialLink *, const void *, size_t, bool) {}
void SerialLinkSilence(SerialLink *) {}
bool SerialLinkApply(int, struct termios *, unsigned) { return false; }
void SerialLinkSetLines(int, int, int) {}
int SerialLinkGetLines(int) { return 0; }
void SerialLinkConfigure(SerialLink *, const SerialLinkConfig &) {}
void SerialLinkSend(SerialLink *, unsigned char) {}
bool SerialLinkReceive(SerialLink *, unsigned char *) { return false; }
void SerialLinkFlushReceive(SerialLink *) {}
void SerialLinkSetReceiveNotify(void (*)(void)) {}

// The emulated serial chip asks for this; only MIDI's speed means anything here
unsigned SerialLinkNearestBaud(unsigned baud)
{
	return baud >= 30625 && baud <= 31875 ? 31250 : baud;
}

// Nor can an app run other programs, so there are no terminals for them (see serial_unix.cpp)
extern "C" int pty_allocate(int *, int *, char *, int) { return 0; }
extern "C" void pty_make_controlling_tty(int *, const char *) {}
