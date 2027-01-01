// Looks through the source for modules, build files and repositories, and keeps what it found in out/discovery
#pragma once

#include "base.h"
#include "json.h"

#include <set>

struct Module {
    std::string name, file, folder;                                            // the file is its BUILD.gn
};

struct Found {
    Words messages, warnings, problems;                                        // for the user
    Words log;
    std::map<std::string, Module> modules;                                     // by their label
    bool modules_changed = false;                                              // since the last scan
    std::string modules_sum, build_files_sum, manifests_sum;
    std::map<std::string, std::string> revisions;                              // the commit and branch of every repository
    std::set<std::string> build_repositories;                                  // those with build files
};

// AGAIN: without what is known from the last scan. NEXT is called when the folders are done and the repositories follow.
Found scan_source(const Path &source, const Path &out, bool again, const std::function<void()> &next = {});

// What GN was last started with. It has to be started again when something of it has changed.
class Generated {
public:
    Generated(const Path &out, const Path &source, const Path &build);
    Words reasons(const Found &found, bool anyway) const;                      // to start it again
    void save(const Found &found);

    bool broken = false;                                                       // the file couldn't be read

private:
    Json record_of(const Found &found) const;

    const Path file, build;
    std::string name;
    Json all;
};
