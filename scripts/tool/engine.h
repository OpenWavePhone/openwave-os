// The browser engine inside Ocean Browser's own folder, with the libraries that only it uses
#pragma once

#include "base.h"

struct Part {
    std::string from, to;     // a pattern in a runtime tree, and where it goes in the app's folder ("/" at the end: into it)
    bool optional = false;
};
extern const std::vector<Part> web_engine;
inline const Words engine_folders = {"lib64", "sbin", "plugins", "qml"};

// Copies what isn't there yet from the first of TREES that has it. Returns the new files.
std::vector<Path> add_engine(const Path &bundle, const std::string &installed_as, const std::vector<Path> &trees,
                             const std::string &patchelf = "patchelf", const std::vector<Part> &parts = web_engine);
// Copies the libraries that the engine needs and BASE doesn't have
std::vector<Path> add_engine_libraries(const Path &bundle, const std::string &installed_as, const std::map<std::string, Path> &libraries,
                                       const std::vector<Path> &base, const std::function<Words(const Path &)> &needed,
                                       const std::string &patchelf = "patchelf");
