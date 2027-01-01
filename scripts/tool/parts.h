// Parts of the commands that are also used on their own, by the tests
#pragma once

#include "base.h"

// prepare-boot: the folders, links and accounts that a tree needs before it can start
void prepare_layout(const Path &tree);

// export-sdk
void overlay(const Path &from, const Path &to);                                // puts a tree over another one
std::string qt_version(const Path &prefix);
Command for_this_computer(const Path &sdk, const Words &words);                // without the settings for the phone's programs
void export_compiler(const Path &sdk, const Path &build, const Path &from);
void export_runtimes(const Path &sdk, const Path &build, const std::string &target);
void export_host_qt(const Path &sdk, const std::string &version, const Path &build, const Path &source, int jobs, const Path &from = {},
                    const Path &dependencies = {});

// pack-sdk
std::string relocatable(const std::string &path, std::string text, Words places);   // a file without the folder it was made in
size_t check_links(const Path &sdk);                                           // fails if one leads out of the SDK
