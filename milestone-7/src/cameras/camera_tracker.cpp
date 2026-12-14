// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "camera_tracker.hpp"
#include "camera_settings.hpp"
#include <algorithm>
#include <cmath>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

namespace nbt { namespace cameras {
namespace {
double seconds() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}
double radians(double deg) { return deg * 0.017453292519943295; }
double eastMetres(const Fix& f, double lon, double scale) {
    double delta = lon - f.lon;
    if (delta > 180) delta -= 360;
    if (delta < -180) delta += 360;
    return delta * scale;
}
bool beforeLatitude(const Camera& c, double lat) { return c.lat < lat; }
bool matches(const Camera& c, int course, int tolerance) {
    if (!c.dirType) return true;
    // Controlled travel heading, not a rear-facing flag. / Азимут движения, без признака съёмки в спину.
    const int d = std::abs(int(c.direction) - course);
    const int diff = std::min(d,360-d);
    return diff <= tolerance || (c.dirType == 2 && 180-diff <= tolerance);
}
}

Alert Tracker::update(const Database& db, const Fix& fix, double now, int range) {
    if (fix.time < 0 || now-fix.time > 4 || range <= 0) {
        *this = Tracker();
        return previous_;
    }
    const double scale = 111195 * std::cos(radians(fix.lat));
    if (anchor_.time < 0) anchor_ = fix;
    const double dx = eastMetres(anchor_, fix.lon, scale), dy = (fix.lat-anchor_.lat)*111195;
    if (dx*dx + dy*dy >= 144) {
        heading_ = (int(std::floor(std::atan2(dx,dy)*57.29577951308232+0.5))+360)%360;
        anchor_ = fix;
    }
    const int course = fix.bearing >= 0 ? fix.bearing % 360 : heading_;
    Alert selected;
    if (course < 0) { previous_ = selected; return selected; }
    const double sn = std::sin(radians(course)), cs = std::cos(radians(course));
    const double span = (range+100)/111195.0;
    const std::vector<Camera>& list = db.records();
    double nearest = range+1, lateral = 0;
    int mode = 0, direction = 0;
    for (std::vector<Camera>::const_iterator it = std::lower_bound(list.begin(),list.end(),fix.lat-span,beforeLatitude);
         it != list.end() && it->lat <= fix.lat+span; ++it) {
        const Camera& c = *it;
        const bool held = previous_.active() && previous_.id == c.id;
        if (!matches(c, course, held ? 70 : 50)) continue;
        const double east = eastMetres(fix, c.lon, scale), north = (c.lat-fix.lat)*111195;
        const double along = east*sn + north*cs, across = std::fabs(east*cs - north*sn);
        if (along > range || across > (held ? 100 : 60) ||
            (held ? along < -50 : (along <= 0 || across > along*0.577350269 || along >= nearest))) continue;
        nearest = along; lateral = across;
        mode = c.dirType; direction = c.direction;
        selected.id = c.id; selected.limit = c.limit; selected.type = c.type; selected.range = range;
        selected.metres = std::max(0,int(along+0.5));
        if (held) break;
    }
    if (selected.active() && (!previous_.active() || previous_.id != selected.id))
        printf("[Camera] matched idx=%u type=%d speed=%d dirtype=%d direction=%d heading=%d distance=%d lateral=%.1f range=%d\n",
               selected.id,selected.type,selected.limit,mode,direction,course,selected.metres,lateral,range);
    previous_ = selected;
    return selected;
}

Service::Service() : running_(false), quit_(false), sample_(-1) { pthread_mutex_init(&lock_,NULL); }
Service::~Service() { stop(); pthread_mutex_destroy(&lock_); }
void Service::start() {
    if (running_) return;
    quit_ = false;
    running_ = pthread_create(&thread_,NULL,entry,this) == 0;
    if (!running_) printf("[Camera] cannot start database worker\n");
}
void Service::stop() {
    if (!running_) return;
    pthread_mutex_lock(&lock_); quit_ = true; pthread_mutex_unlock(&lock_);
    pthread_join(thread_,NULL);
    running_ = false;
}
void Service::post(int32_t lat, int32_t lon, int bearing) {
    pthread_mutex_lock(&lock_);
    fix_.lat = lat/1e7; fix_.lon = lon/1e7; fix_.bearing = bearing; fix_.time = seconds();
    pthread_mutex_unlock(&lock_);
}
Alert Service::current(double now) {
    pthread_mutex_lock(&lock_);
    Alert value = now-sample_ <= 4 ? alert_ : Alert();
    pthread_mutex_unlock(&lock_);
    return value;
}
void* Service::entry(void* arg) { static_cast<Service*>(arg)->run(); return NULL; }
void Service::run() {
    Database database;
    Tracker tracker;
    const FilePath path = appFile("cameras.txt");
    double nextLoad = 0;
    int lastRange = -1, lastStatus = -1;
    for (;;) {
        pthread_mutex_lock(&lock_);
        const bool quit = quit_;
        pthread_mutex_unlock(&lock_);
        if (quit) return;
        const int range = flagSet(enabledFlag) ? warningDistance() : 0;
        if (range != lastRange) {
            printf("[Camera] enabled=%d distance=%d\n",range!=0,range);
            lastRange = range;
            nextLoad = 0;
        }
        if (range && seconds() >= nextLoad) {
            if (database.reload(path.c_str())) tracker = Tracker();
            nextLoad = seconds()+5;
        }
        pthread_mutex_lock(&lock_);
        const Fix fix = fix_;
        pthread_mutex_unlock(&lock_);
        const double now = seconds();
        const int state = !range ? 0 : fix.time < 0 ? 1 : now-fix.time > 4 ? 2 : 3;
        if (state != lastStatus) {
            printf("[Camera] status=%s\n",state==0?"disabled":state==1?"waiting for GPS":state==2?"stale GPS":"tracking");
            lastStatus = state;
        }
        const Alert next = tracker.update(database,fix,now,range);
        pthread_mutex_lock(&lock_);
        const Alert old = alert_;
        alert_ = next; sample_ = fix.time;
        pthread_mutex_unlock(&lock_);
        if (old.active() && (!next.active() || old.id != next.id))
            printf("[Camera] ended idx=%u\n",old.id);
        usleep(250000);
    }
}
} }
