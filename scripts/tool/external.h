// The parts of external-build that are also used on their own, by the tests
#pragma once

#include "base.h"
#include "json.h"

#include <set>

// One file, folder or link that a project installed
struct Installed {
    enum Kind { file, folder, link } kind = file;
    unsigned mode = 0;
    unsigned long size = 0;
    std::string text;                                                          // the checksum, or where the link leads
    bool operator==(const Installed &) const = default;
};
using Files = std::map<std::string, Installed>;                                // by their path below the install root
using FolderModes = std::map<std::string, std::set<unsigned>>;

// Brings a copy of a source up to date, without objects that an earlier build left in it. RECORD lists what was copied.
void sync_source(const Path &source, const Path &copy, const Path &record);
// Makes CMake look again for all features, apart from those that ARGUMENTS set
void drop_computed_features(const Path &cache, const Words &arguments);
// Takes files out of the install root, unless they belong to OTHERS as well
void retract(const Files &files, const Path &root, const Files &others);
void merge_files(const Path &from, const Path &root, const Files &files, const Files &before, const Files &others);
// Gives folders the mode that they have here, unless another project wants a different one
void reconcile_folders(const Files &files, const Path &root, const FolderModes &others);
