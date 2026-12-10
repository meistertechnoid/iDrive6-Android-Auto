// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#pragma once

#include "aa_sensor_msg.hpp"
#include "cluster/hudterm_junction.hpp"
#include <pthread.h>
#include <string>
#include <vector>

namespace nbt { namespace kombinav { namespace wbjunction {

// Position history and all matching inputs use the same monotonic clock.
struct Input {
    std::vector<LocationFix> fixes;
    uint32_t step, position;
    int type;
    double metres, now;
    Input() : step(0), position(0), type(0), metres(-1), now(0) {}
};

struct Coord {
    int32_t lat, lon, level;
    Coord(int32_t a = 0, int32_t b = 0, int32_t l = 0) : lat(a), lon(b), level(l) {}
    bool operator<(const Coord& other) const;
    bool operator==(const Coord& other) const;
};

struct Road {
    std::vector<Coord> points;
    int direction; // 0 either, 1 in KML order, -1 in reverse KML order
    Road() : direction(0) {}
};

struct Map {
    std::vector<Road> roads;
};

// Select an explicitly reviewed road layer in the BMW diagnostic KML.
bool readMap(const char* path, const std::string& roadLayer, bool trace, Map& map, std::string& error,
             bool allowBmdStyle = false);
bool pictureFor(const Map& map, const Input& input, const hudterm::Rect& box, bool trace,
                hudterm::Picture& picture, std::string& reason);

// Runs the optional native exporter, filesystem reads, XML parsing and matching
// on a 6WB-only worker. The display takes completed pictures without blocking on I/O.
class Worker {
public:
    Worker();
    ~Worker();
    void start();
    void stop();
    void offer(const Input* input, const hudterm::Rect& box);
    bool picture(uint32_t step, int type, double now, hudterm::Picture& picture, uint64_t& revision);
    bool enabled() const { return driveTest_ || !file_.empty() || !exporter_.empty(); }
    bool trace() const { return trace_; }

private:
    Worker(const Worker&);
    Worker& operator=(const Worker&);
    static void* entry(void* self);
    static bool stopping(void* self);
    void run();

    const std::string file_, layer_, exporter_;
    const bool driveTest_, trace_;
    pthread_mutex_t mutex_;
    pthread_cond_t update_;
    pthread_t thread_;
    bool started_, stop_, pending_, active_;
    uint64_t generation_, revision_;
    Input input_;
    hudterm::Rect box_;
    hudterm::Picture ready_;
    uint32_t readyStep_;
    int readyType_;
    double readyTime_;
    const char* waiting_;
};

void traceAa(uint16_t message, const uint8_t* body, size_t len, uint32_t step, uint32_t position, double now);
void traceFix(const LocationFix& fix);

} } }
