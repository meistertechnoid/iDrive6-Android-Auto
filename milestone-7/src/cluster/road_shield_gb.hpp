// United Kingdom road numbers (Google Maps-style) / Дороги Великобритании
#pragma once
#include "cluster/road_shield_rules.hpp"

namespace nbt { namespace signs {
// M roads: blue, white text. A roads: green, yellow text (the name cannot tell a primary A road from a
// non-primary one, so every A road uses the primary-route green, as Google Maps does). B roads: white, black text.
// A roads with motorway status, such as A48(M), take motorway blue; the "(M)" is dropped from the label because
// the shield font has no brackets, and removed from the street text with the number.
// M, A and B clash with other countries' prefixes (Germany, Italy, Russia), so this needs NBT_ROAD_COUNTRY=GB.
inline bool gbShield(const hudterm::TextUnits& text, bool knownCountry, Shield& shield) {
    if (!knownCountry) return false;
    for (size_t i = 0; i < text.size(); ++i) {
        if (i && !routeDelimiter(text[i - 1])) continue;

        const uint16_t letter = routeLetter(text[i]);
        if (letter != 'M' && letter != 'A' && letter != 'B') continue;

        size_t j = i + 1;
        const size_t start = j;
        while (j < text.size() && text[j] >= '0' && text[j] <= '9') ++j;
        const size_t digits = j - start;
        if (!digits || text[start] == '0') continue;
        if (letter == 'M' && digits > 3) continue;
        if (letter == 'A' && digits > 4) continue;
        if (letter == 'B' && (digits < 3 || digits > 4)) continue;

        // "(M)" straight after an A road number marks motorway status.
        bool motorway = letter == 'M';
        size_t end = j;
        if (letter == 'A' && j + 2 < text.size() && text[j] == '(' && routeLetter(text[j + 1]) == 'M' &&
            text[j + 2] == ')') {
            motorway = true;
            end = j + 3;
        }
        if (end < text.size() && !routeDelimiter(text[end])) continue;

        shield.label = std::string(1, (char)letter);
        for (size_t k = start; k < j; ++k) shield.label += (char)text[k];
        shield.routeBegin = i;
        shield.routeEnd = end;
        shield.shape = Rectangle;
        if (motorway) {
            shield.background = 0xff0079c1;               // motorway blue
            shield.ink = shield.border = 0xffffffff;
        } else if (letter == 'A') {
            shield.background = 0xff00703c;               // primary route green
            shield.ink = 0xffffd500;                      // primary route yellow
            shield.border = 0xffffffff;
        } else {
            shield.background = 0xffffffff;               // B road: white with black text and border
            shield.ink = shield.border = 0xff000000;
        }
        return true;
    }
    return false;
}
} }
