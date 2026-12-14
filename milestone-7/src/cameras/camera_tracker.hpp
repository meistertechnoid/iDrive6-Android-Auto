// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#pragma once
#include "camera_database.hpp"
#include <pthread.h>
#include <stdint.h>
namespace nbt { namespace cameras {
class Tracker {
    Fix anchor_;
    Alert previous_;
    int heading_;
public:
    Tracker() : heading_(-1) {}
    Alert update(const Database&, const Fix&, double now, int range);
};
// Only the worker reads CSV. / Только фоновый поток читает базу.
class Service {
    pthread_mutex_t lock_;
    pthread_t thread_;
    bool running_, quit_;
    Fix fix_;
    Alert alert_;
    double sample_;
    static void* entry(void*);
    void run();
public:
    Service();
    ~Service();
    void start();
    void stop();
    void post(int32_t lat, int32_t lon, int bearing);
    Alert current(double now);
};
} }
