// Turns the Application.toml of an app into its manifest.json and its desktop entry
#pragma once

#include <string>

struct Bundle {
    std::string manifest;
    std::string desktop_entry; // empty for a library, which can't be started
};

// Throws a std::runtime_error that names everything that is wrong with the file. Only the apps that come with OpenWave are
// system apps.
Bundle make_bundle(const std::string &application_toml, bool system);
