// OpenWave's SELinux policy: compiled on this computer, put into a tree, and checked there
#pragma once

#include "base.h"

int policy_version();
std::string policy_name();          // policy.33
std::string policy_file();          // where it is in the system

void remove_old_policies(const Path &folder);
void prepare_policy_folders(const Path &tree);
void verify_policy(const Path &tree, const std::string &target);
void build_policy(const Path &sdk, const std::string &target, const Path &stage, const Path &work);
