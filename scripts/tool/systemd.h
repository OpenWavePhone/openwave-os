// Adds systemd, D-Bus and OpenWave's services to a copy of the runtime tree, and checks the result
#pragma once

#include "base.h"

struct Stages {
    Path systemd, sysroot, units, dbus;
    Path services, packages;      // empty: without
};
Stages usual_stages();
void stage_systemd(const Path &tree, const Stages &stages);
size_t stage_services(const Path &services, const Path &tree);        // returns how many files it placed
Words problems_of(const Path &tree);
