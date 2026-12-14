// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#pragma once
#include "cluster/hudterm_digits.hpp"
#include "cluster/hudterm_junction.hpp"

namespace nbt { namespace hudterm { namespace wb {
// Palette index 5 matched a red row in the 6WB pixel test.
// Цвет 5 соответствовал красной полосе при проверке на 6WB.
inline Picture cameraSignPicture(int limit) {
    Picture picture;
    const int center = 22;
    for (int ring = 0; ring < 2; ++ring) {
        Item disc;
        disc.colour = ring ? 4 : 5;
        disc.poly.type = kPolygon;
        const int radius = ring ? 16 : 21;
        for (int angle = 0; angle < 360; angle += 15)
            disc.poly.pts.push_back(shapes::pt(center + mulTrig(radius, icos(angle)),
                                              center + mulTrig(radius, isin(angle))));
        picture.push_back(disc);
    }
    const int height = limit >= 100 ? 12 : 18;
    Shape numeral;
    digits::drawNumber(limit, center, center - height/2, height, numeral);
    for (size_t i = 0; i < numeral.size(); ++i) {
        Item glyph;
        glyph.colour = 3;
        glyph.poly = numeral[i];
        picture.push_back(glyph);
    }
    return picture;
}

} } }
