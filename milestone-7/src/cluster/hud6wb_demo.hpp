// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef CLUSTER_HUD6WB_DEMO_HPP
#define CLUSTER_HUD6WB_DEMO_HPP
#include "cluster/nav_msg.hpp"
namespace nbt { namespace kombinav {
inline NavView demo6wbScene(unsigned index) {
    static const int types[] = {36, 8, 7, 35, 11, 25, 37, 40};
    static const char* roads[] = {
        "TEST 01 - Display", "TEST 02 - Ленинский проспект",
        "TEST 03 - München Straße", "TEST 04 - Piazza Venezia",
        "TEST 05 - Кириллица Ёё", "TEST 06 - A 123",
        "TEST 07 - Fähre", "TEST 08 - Arrivo"
    };
    static const char* distances[] = {"50", "100", "150", "200", "250", "300", "400", "0.5"};
    const unsigned n = index % 8;
    NavView v;
    v.aa_type = types[n];
    v.road = roads[n];
    v.dist_text = distances[n];
    v.aa_unit = n == 7 ? 2 : 1;
    v.has_step_m = true;
    v.step_m = 50 + n * 50;
    v.has_exit_angle = n == 3;
    v.exit_angle = 90;
    v.has_exit_number = n == 3;
    v.exit_number = 2;
    v.has_next = true;
    v.next_type = types[(n + 1) % 8];
    v.step_seq = index + 1;
    for (unsigned i = 0; i < 3; ++i) {
        AaLane lane;
        lane.push_back(LaneDirection( (i == 0 ? 2 : i == 1 ? 4 : 6), i == n % 3));
        v.lanes.push_back(lane);
    }
    return v;
}
} }
#endif
