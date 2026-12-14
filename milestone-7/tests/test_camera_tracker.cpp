// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "cameras/camera_tracker.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <unistd.h>
using namespace nbt::cameras;

int main() {
    Camera c;
    assert(parseCamera("4,60.651221,56.805247,1,80,1,24",c));
    assert(c.id==4 && c.lon==60.651221 && c.lat==56.805247 && c.type==1 && c.limit==80 && c.direction==24);
    assert(parseCamera("8,60.634961,56.797482,3,60,1,121",c) && c.type==3 && c.limit==60);
    assert(parseCamera(" 0, 60, 56, 1, 0, 0, // all",c) && !c.limit);
    assert(!parseCamera("1,60,56,1,60,1,",c));
    assert(!parseCamera("1,60,56,1,60,3,0",c));
    assert(!parseCamera("1,60,96,1,60,1,2",c));
    assert(!parseCamera("1,60,nan,1,60,1,0",c));
    assert(!parseCamera("1,60,56,1,60,1,360",c));

    char path[80];
    snprintf(path,sizeof(path),"camera-test-%ld.txt",(long)getpid());
    FILE* file = fopen(path,"w");
    assert(file);
    fprintf(file,"\xef\xbb\xbfIDX,X,Y,TYPE,SPEED,DIRTYPE,DIRECTION // OpenSpeedcam 13-12-2026 19:16\n"
                 "4,60.651221,56.805247,1,80,1,24\n5,60.651473,56.805182,1,80,1,221\n"
                 "8,60.634961,56.797482,3,60,1,121\n9,60.634382,56.797462,3,60,1,251\n"
                 "10,60.634054,56.7977,3,60,1,307\n");
    fclose(file);
    Database db;
    assert(db.reload(path) && db.records().size()==5);
    Fix f; f.time=10; f.bearing=24; f.lon=60.65056; f.lat=56.80443;
    Tracker t;
    assert(t.update(db,f,10,300).id==4);
    file = fopen(path,"w"); assert(file);
    fprintf(file,"# test\n0,0,0,1,80,1,359\n0,0,0,1,80,1,359\n"
                 "1,1,0,2,0,2,0\n2,2,0,3,60,0,\n3,3,0,4,110,1,0\n4,4,0,5,50,0,0\n"
                 "5,5,0,101,0,0,0\nbad row\n");
    for (int i=0;i<18000;++i) fprintf(file,"%d,10,41,1,80,0,0\n",100+i);
    fclose(file);
    assert(db.reload(path) && db.records().size()==18005);
    f.lon=0; f.bearing=1;
    const int ranges[]={300,500,1000};
    for (int range:ranges) {
        Tracker tr;
        f.lat=-(range+1)/111195.;
        assert(!tr.update(db,f,10,range).active());
        f.lat=-(range-1)/111195.;
        Alert a=tr.update(db,f,10,range);
        assert(a.active() && a.id==0 && a.metres==range-1 && a.limit==80);
        assert(!tr.update(db,f,15,range).active());
    }
    f.lat=-0.004; f.bearing=0;
    assert(t.update(db,f,10,500).active());
    assert(!t.update(db,f,10,300).active());
    f.lat=0.001; f.bearing=180;
    assert(!t.update(db,f,10,500).active());
    f.lon=1;
    assert(t.update(db,f,10,500).type==2 && !t.update(db,f,10,500).limit);
    f.lon=2;
    assert(t.update(db,f,10,500).type==3);
    f.lat=-0.001;
    assert(!t.update(db,f,10,500).active());
    f.lon=3; f.bearing=-1;
    Tracker fallback;
    assert(!fallback.update(db,f,10,500).active());
    f.lat=-0.0007; f.time++;
    assert(fallback.update(db,f,11,500).type==4);
    assert(!fallback.update(db,f,11,0).active());
    f.bearing=0; f.lon=4;
    assert(t.update(db,f,11,500).type==5);
    f.lat=0.0006;
    assert(!t.update(db,f,11,500).active());
    assert(remove(path)==0);
    db.reload(path);
    assert(db.records().empty());
    puts("test_camera_tracker OK");
}
