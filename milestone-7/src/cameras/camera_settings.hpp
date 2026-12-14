// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#pragma once
#include "../nbt_paths.hpp"
#include <string.h>
namespace nbt { namespace cameras {
static const char* const enabledFlag = "6wb-speed-camera-warning";
static const char* const distanceFile = "6wb-speed-camera-distance";
static const int ranges[] = {1000, 500, 300};
inline int warningDistance() {
    char value[24];
    if (flagText(distanceFile, value, sizeof(value))) {
        if (!strcmp(value, "1000")) return 1000;
        if (!strcmp(value, "300")) return 300;
    }
    return 500;
}
} }
