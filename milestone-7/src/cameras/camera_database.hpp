// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#pragma once
#include "camera_types.hpp"
#include <vector>
#include <sys/stat.h>
namespace nbt { namespace cameras {
bool parseCamera(const char* line, Camera& camera);
class Database {
    time_t modified_;
    off_t size_;
    int error_;
    std::vector<Camera> records_;
    bool failure(const char* path, int code);
public:
    Database() : modified_(0), size_(-1), error_(0) {}
    bool reload(const char* path);
    const std::vector<Camera>& records() const { return records_; }
};
} }
