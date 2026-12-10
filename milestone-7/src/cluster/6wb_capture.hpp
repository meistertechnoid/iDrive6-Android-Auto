// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#pragma once

#include <cstdio>
#include <string>

namespace nbt { namespace kombinav { namespace wbjunction {

const char kCaptureCommand[] = "--6wb-junction-capture";
const unsigned kMaxCaptureViews = 6;
int nativeCaptureMain(int argc, char** argv);

inline std::string capturePath(const std::string& base, unsigned view) {
    if (!view) return base;
    char suffix[24];
    snprintf(suffix, sizeof(suffix), ".%u.kml", view);
    const size_t size = base.size();
    const bool hasExtension = size >= 4 && base.compare(size - 4, 4, ".kml") == 0;
    return base.substr(0, hasExtension ? size - 4 : size) + suffix;
}

} } }
