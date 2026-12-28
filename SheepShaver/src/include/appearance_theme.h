/*
 *  appearance_theme.h - Beige Box: puts our theme in Mac OS 8.5 to 9
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef APPEARANCE_THEME_H
#define APPEARANCE_THEME_H

#include <string>

// Other results are errors of the old Mac's File Manager
enum { THEME_ADDED = 0, THEME_THERE = 1, THEME_OLD_SYSTEM, THEME_NAME_TAKEN, THEME_NO_ANSWER };

// From any thread. resource_fork is what the file will have
extern void AppearanceThemeInstall(const std::string &resource_fork, void (*done)(int result));

extern void AppearanceThemeReset(void);			// The old Mac restarted
extern void AppearanceThemeTick(void);			// 60 times a second
extern bool AppearanceThemePending(void);		// There's something for the filter to do
extern void AppearanceThemeFilter(void);		// From our GetNextEvent filter

#endif
