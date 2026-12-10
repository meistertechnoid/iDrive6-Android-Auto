// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "cluster/6wb_junction.hpp"
#include <cassert>
#include <cstdio>

using namespace nbt::kombinav::wbjunction;
using namespace nbt::hudterm;

int main() {
    const char* fixture = "tests/fixtures/junction_6wb_synthetic.kml";
    const Rect box = {31, 0, 188, 157};
    const Coord junction(100000000, 300001370);
    Map map;
    std::string reason;
    assert(!readMap(fixture, "", false, map, reason));
    assert(readMap(fixture, "Roads", true, map, reason));
    assert(map.roads.size() == 4 && map.roads[1].direction == 1);
    Map driveMap;
    assert(readMap(fixture, "", false, driveMap, reason, true));
    assert(driveMap.roads.size() == map.roads.size() && driveMap.roads[1].direction == 1);

    Input input;
    input.step = 2;
    input.position = 7;
    input.type = 7;
    input.metres = 85;
    input.now = 10;
    nbt::LocationFix fix;
    fix.lat_e7 = 99991892;
    fix.lon_e7 = 300000000;
    fix.rx_ms = 9000;
    fix.accuracy_e3 = 3000;
    input.fixes.push_back(fix);
    fix.lat_e7 = 99992812;
    fix.rx_ms = 9800;
    input.fixes.push_back(fix);

    Picture picture;
    assert(pictureFor(map, input, box, true, picture, reason));
    unsigned roads = 0, route = 0;
    bool rightRoad = false, offset = false, leftTurn = false;
    for (size_t i = 0; i < picture.size(); ++i) {
        const Item& item = picture[i];
        assert(item.colour == 3 || item.colour == 4);
        assert(item.poly.pts.size() <= 99);
        if (item.colour == 3) ++roads;
        else ++route;
        for (size_t j = 0; j < item.poly.pts.size(); ++j) {
            const Point& point = item.poly.pts[j];
            assert(point.x >= box.x0 && point.x <= box.x1 && point.y >= box.y0 && point.y <= box.y1);
            rightRoad |= item.colour == 3 && point.x > 150;
            offset |= item.colour == 4 && point.y > 119 && point.x < 100;
            leftTurn |= item.colour == 4 && point.y < 90 && point.x < 80;
        }
    }
    assert(roads >= 4 && route && rightRoad && offset && leftTurn);

    Road alternative;
    alternative.points.push_back(junction);
    alternative.points.push_back(Coord(100002400, 299997500));
    map.roads.push_back(alternative);
    assert(!pictureFor(map, input, box, true, picture, reason));
    assert(picture.empty() && reason == "multiple possible turns");
    map.roads.back().points[0].level = 2000000; // A grade-separated branch cannot be selected as the turn.
    assert(pictureFor(map, input, box, false, picture, reason));

    input.now = 16;
    assert(!pictureFor(map, input, box, false, picture, reason));
    assert(picture.empty() && reason == "stale GPS");
    puts("test_6wb_junction OK");
}
