// What the tools need to know about programs and shared libraries
#pragma once

#include "base.h"

constexpr int x86_64_machine = 62, arm64_machine = 183, shared_object = 3;

struct Elf {
    int machine = 0;
    Words needed;          // libraries
    Words runpaths;        // each as it is written in the file
    std::string loader;    // empty for a library
};

int machine_of(const std::string &target);     // fails for a target that OpenWave doesn't have
bool is_elf(const Path &path);                 // a file, not a link to one
int elf_machine(const Path &path);             // 0 if it isn't a 64-bit little-endian one
int elf_type(const Path &path);
Elf read_elf(const Path &path);
