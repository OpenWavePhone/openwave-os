// OpenWave's own RPM packages: the list of them, making them, and installing them into a tree
#pragma once

#include "json.h"
#include "base.h"

// packaging/packages.json and the lists that OPENWAVE_PACKAGE_REGISTRIES names (with a colon between them). These can
// only add packages, and their paths start at their own folder, so that a package can live outside this tree.
Json package_list();
void install_packages(const Path &tree, const Path &packages, const Words &names = {}, const std::string &rpm = {});
