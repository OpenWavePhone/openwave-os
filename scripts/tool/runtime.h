// Checks of a runtime tree: libraries that the loader finds, and the graphics libraries of the last Mesa build
#pragma once

#include "json.h"
#include "programs.h"

// A path as the phone sees it: links are followed inside TREE, never on this computer
Path guest_path(const Path &tree, const std::string &path);

// Links in usr/lib64 for the libraries in lib and usr/lib, where the loader doesn't look. Returns the new ones.
Words library_aliases(const Path &tree, const std::string &target);

// The program in front of a command that runs inside TREE
Words guest_runner(const Path &tree);
// Loads PROGRAM and its libraries inside TREE, without starting it, and fails if anything is missing
std::string loader_list(const Path &tree, const std::string &program, const std::string &target);
// The same for every program that OpenWave starts with, apart from those that come later. Returns how many.
size_t verify_core_loader(const Path &tree, const std::string &target, const Words &installed_later = {});

inline const char *const mesa_record = "etc/openwave/mesa-build.json";
inline const Words mesa_libraries = {"usr/lib64/libEGL.so.1", "usr/lib64/libGLESv2.so.2", "usr/lib64/libgbm.so.1"};
Json verify_mesa_runtime(const Path &tree, const Path &record = {});
