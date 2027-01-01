// A small source folder with GN files, like OpenWave's own
#pragma once

#include "tests/check.h"

struct Tree {
    explicit Tree(bool with_git = true);
    Path put(const std::string &file, std::string_view text) const { return ::put(source / file, text); }
    void change(const std::string &file, const std::string &before, const std::string &after) const;
    void add(const std::string &file, const std::string &text) const { put(file, read(source / file) + text); }
    void git(const Words &words) const { git_in(source, words); }
    static void git_in(const Path &folder, Words words);
    static void new_repository(const Path &folder);

    TemporaryFolder folder;
    const Path source = folder.path / "tree", out = source / "out";
};
