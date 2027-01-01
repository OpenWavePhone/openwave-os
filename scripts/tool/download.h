#pragma once

#include "base.h"

// Gets URL with curl. ARCHIVE only appears if its SHA-256 is SUM.
void download(const std::string &url, const std::string &sum, const Path &archive);
