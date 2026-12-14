// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#pragma once
namespace nbt { namespace cameras {
enum Type { Stationary=1, Signal=2, RedLight=3, Section=4, Mobile=5 };
struct Camera {
    double lat, lon;
    unsigned id;
    unsigned short direction;
    unsigned char type, limit, dirType;
};
struct Fix {
    double lat, lon, time;
    int bearing;
    Fix() : lat(0), lon(0), time(-1), bearing(-1) {}
};
struct Alert {
    unsigned id;
    int type, metres, limit, range;
    Alert() : id(0), type(0), metres(0), limit(0), range(500) {}
    bool active() const { return type != 0; }
};
} }
