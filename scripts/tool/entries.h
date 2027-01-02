// The phone's own .desktop files, for every program that reads them
#pragma once

#include "base.h"

// The list of apps for each file type, the way update-desktop-database writes it. GLib doesn't read the entries for this.
std::string mime_cache(const Path &applications);
// A second entry of an app that has one in its bundle. An older tree can still contain it.
bool former_entry(const std::string &path);
