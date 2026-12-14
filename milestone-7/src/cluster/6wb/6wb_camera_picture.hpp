// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#pragma once
#include "cameras/camera_types.hpp"
#include "cluster/hudterm_junction.hpp"

namespace nbt { namespace hudterm { namespace wb {
inline void cameraPoly(Picture& picture, int x, const Point* points, size_t count, uint8_t colour, bool mirror = false) {
    Item item;
    item.colour = colour;
    item.poly.type = kPolygon;
    for (size_t i = 0; i < count; ++i)
        item.poly.pts.push_back(shapes::pt(x + (mirror ? 19-points[i].x : points[i].x), points[i].y));
    picture.push_back(item);
}

inline void cameraRect(Picture& picture, int x, int y, int w, int h, uint8_t colour) {
    const Point vertices[] = {{0, int16_t(y)}, {int16_t(w), int16_t(y)},
                              {int16_t(w), int16_t(y+h)}, {0, int16_t(y+h)}};
    cameraPoly(picture, x, vertices, 4, colour);
}

inline void cameraWheel(Picture& picture, int x, int y, int radius, uint8_t colour) {
    Point points[16];
    for (int i = 0; i < 16; ++i)
        points[i] = shapes::along(0, y, i*360/16, radius, 0);
    cameraPoly(picture, x, points, 16, colour);
}

inline void roadsideUnit(Picture& pic, int camera, int y, bool mirror) {
    cameraRect(pic,camera,y,19,30,4);
    const Point lens[] = {{21,int16_t(y+4)},{29,int16_t(y+7)},{29,int16_t(y+23)},{21,int16_t(y+26)}};
    cameraPoly(pic,camera,lens,4,4,mirror);
    cameraRect(pic,camera+4,y+8,11,3,0);
    cameraRect(pic,camera+4,y+16,11,3,0);
}

// A white housing with three lights. / Светофор с тремя секциями.
inline void signalHead(Picture& pic, int x, bool red) {
    cameraRect(pic,x-12,32,24,61,4);
    cameraRect(pic,x-10,34,20,57,0);
    for (int i=0; i<3; ++i) cameraWheel(pic,x,44+i*18,7,i==0 && red ? 5 : 3);
    cameraRect(pic,x-2,93,4,22,4);
}

inline Picture cameraPicture(int type, bool rear = false) {
    const uint8_t white = 4, dark = 0;
    int car = rear ? 100 : 27;
    Picture pic;
    if (type == cameras::Section) {
        // Paired posts mark the measured section. / Две стойки обозначают участок контроля.
        car = 59;
        for (int side=0; side<2; ++side) {
            const int x = side ? 187 : 15;
            roadsideUnit(pic,x,42,side!=0);
            cameraRect(pic,x+7,74,5,41,4);
        }
        for (int x=56;x<=150;x+=18) cameraRect(pic,x,46,10,3,3);
    } else if (type == cameras::Signal || type == cameras::RedLight) {
        const bool red = type == cameras::RedLight;
        signalHead(pic,186,red);
        if (red) {
            cameraRect(pic,144,74,5,41,4);
            cameraRect(pic,134,59,25,15,4);
            cameraRect(pic,137,64,19,5,5);
        } else {
            roadsideUnit(pic,143,43,true);
            cameraRect(pic,162,55,12,5,4);
        }
    } else if (type == cameras::Mobile) {
        roadsideUnit(pic,173,54,true);
        const Point legs[] = {{-3,85},{3,85},{21,115},{14,115},{0,93},{-14,115},{-21,115}};
        cameraPoly(pic,182,legs,7,4);
        cameraRect(pic,180,89,4,26,4);
    } else {
        const int camera = rear ? 29 : 179;
        const Point base[] = {{0,115},{3,109},{16,109},{19,115}};
        roadsideUnit(pic,camera,47,!rear);
        cameraRect(pic,camera+7,80,5,32,white);
        cameraPoly(pic,camera,base,4,white);
    }

    const Point body[] = {{0,91},{5,82},{16,79},{29,64},{61,64},{75,78},{91,81},
                          {99,87},{102,100},{97,106},{5,106},{0,101}};
    const Point rearWindow[] = {{22,79},{32,68},{46,68},{46,79}};
    const Point frontWindow[] = {{50,68},{59,68},{70,79},{50,79}};
    cameraPoly(pic,car,body,sizeof(body)/sizeof(*body),white);
    cameraPoly(pic,car,rearWindow,4,dark);
    cameraPoly(pic,car,frontWindow,4,dark);
    cameraRect(pic,car+92,87,7,3,dark);
    for (int i = 0; i < 2; ++i) {
        const int wheel = car + 23 + i*61;
        cameraWheel(pic,wheel,105,10,dark);
        cameraWheel(pic,wheel,105,7,white);
        cameraWheel(pic,wheel,105,3,dark);
    }
    return pic;
}

} } }
