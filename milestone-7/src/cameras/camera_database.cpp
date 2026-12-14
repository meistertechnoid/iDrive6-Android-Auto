// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "camera_database.hpp"
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
namespace nbt { namespace cameras {
namespace {
const char* skip(const char* p) {
    return p + strspn(p, " \t\r\n");
}
bool number(const char*& p, unsigned max, unsigned& result, bool last = false) {
    p = skip(p);
    if (*p < '0' || *p > '9') return false;
    char* end;
    errno = 0;
    unsigned long n = strtoul(p, &end, 10);
    if (errno || n > max) return false;
    result = (unsigned)n;
    p = skip(end);
    if (last) return !*p || *p == '#' || !strncmp(p, "//", 2);
    if (*p != ',') return false;
    ++p;
    return true;
}
bool coordinate(const char*& p, double limit, double& out) {
    char* end;
    errno = 0;
    out = strtod(p, &end);
    if (end == p || errno || !(out >= -limit && out <= limit)) return false;
    p = skip(end);
    if (*p != ',') return false;
    ++p;
    return true;
}
bool byId(const Camera& a, const Camera& b) { return a.id < b.id; }
bool sameId(const Camera& a, const Camera& b) { return a.id == b.id; }
bool byLatitude(const Camera& a, const Camera& b) { return a.lat < b.lat; }
}

bool parseCamera(const char* p, Camera& c) {
    unsigned type, limit, mode, angle = 0;
    if (!number(p, 0xffffffffu, c.id) || !coordinate(p, 180, c.lon) || !coordinate(p, 90, c.lat)
        || !number(p, 255, type) || !number(p, 250, limit) || !number(p, 2, mode)) return false;
    p = skip(p);
    if ((mode || (*p && *p != '#' && strncmp(p, "//", 2))) && !number(p, 359, angle, true)) return false;
    c.type = type; c.limit = limit; c.dirType = mode; c.direction = angle;
    return true;
}

bool Database::failure(const char* path, int code) {
    if (code != error_)
        printf("[Camera] database file=%s error=%d (%s) retained=%u\n", path, code,
               code == -1 ? "no valid cameras" : strerror(code), (unsigned)records_.size());
    error_ = code;
    return false;
}

bool Database::reload(const char* path) {
    struct stat st;
    if (stat(path, &st)) {
        const int e = errno;
        if (e == ENOENT || e == ENOTDIR) { records_.clear(); size_ = -1; }
        return failure(path, e);
    }
    if (!S_ISREG(st.st_mode)) return failure(path, EINVAL);
    if (!error_ && size_ == st.st_size && modified_ == st.st_mtime) return false;
    FILE* file = fopen(path, "r");
    if (!file) return failure(path, errno);
    std::vector<Camera> data;
    unsigned invalid = 0, skipped = 0;
    char line[512], date[40] = "-";
    while (fgets(line, sizeof(line), file)) {
        if (!strchr(line, '\n') && !feof(file)) {
            int ch;
            do { ch = fgetc(file); } while (ch != EOF && ch != '\n');
            ++invalid; continue;
        }
        const char* p = skip(line);
        if (!strncmp(p, "\xef\xbb\xbf", 3)) p = skip(p+3);
        if (!*p || *p == '#' || !strncmp(p, "//", 2)) continue;
        if (!strncmp(p, "IDX", 3)) {
            const char* stamp = strstr(p, "OpenSpeedcam ");
            if (stamp) sscanf(stamp, "OpenSpeedcam %39[0-9: -]", date);
            continue;
        }
        Camera c;
        if (!parseCamera(p, c)) { ++invalid; continue; }
        if (c.type < Stationary || c.type > Mobile) { ++skipped; continue; }
        data.push_back(c);
    }
    int error = ferror(file) ? (errno ? errno : EIO) : 0;
    fclose(file);
    if (error) return failure(path, error);
    struct stat end;
    if (stat(path, &end) || st.st_mtime != end.st_mtime || st.st_size != end.st_size || st.st_ino != end.st_ino)
        return failure(path, EAGAIN);
    if (data.empty() && invalid) return failure(path, -1);
    std::stable_sort(data.begin(), data.end(), byId);
    const unsigned before = data.size();
    data.erase(std::unique(data.begin(), data.end(), sameId), data.end());
    // Latitude index for bounded range queries. / Индекс по широте для поиска рядом с машиной.
    std::sort(data.begin(), data.end(), byLatitude);
    unsigned types[6] = {}, dirs[3] = {};
    for (size_t i=0; i<data.size(); ++i) { ++types[data[i].type]; ++dirs[data[i].dirType]; }
    records_.swap(data);
    modified_ = st.st_mtime; size_ = st.st_size; error_ = 0;
    printf("[Camera] OpenSpeedcam file=%s date=%s loaded=%u invalid=%u skipped=%u duplicates=%u "
           "TYPE[1..5]=%u,%u,%u,%u,%u DIRTYPE[0..2]=%u,%u,%u\n", path, date, (unsigned)records_.size(),
           invalid, skipped, before-(unsigned)records_.size(), types[1], types[2], types[3], types[4], types[5],
           dirs[0], dirs[1], dirs[2]);
    return true;
}
} }
