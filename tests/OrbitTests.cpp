#include "MovesAim.h"
#include "MovesCameraState.h"
#include "MovesMotion.h"
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <thread>

namespace punchy_moves::camera {
using namespace detail;
#include "Frame.inc"
}
using namespace punchy_moves::camera;
int checks=0;
#define CHECK(expr) do { ++checks; if (!(expr)) { std::cerr<<"failed "<<__LINE__<<" "<<#expr<<"\n"; std::exit(1); } } while (0)
bool close(float a,float b) { return std::abs(a-b)<.0001f; }

void signs() {
    for (float pitch:{-90.f,-57.f,0.f,44.f,90.f})
    for (float yaw:{-179.f,-90.f,0.f,175.f,180.f})
    for (float horizontal:{-360.f,-55.f,0.f,25.f,355.f})
    for (float vertical:{-200.f,-10.f,0.f,65.f,140.f}) {
        State s;
        s.look={yaw,pitch};s.ready=true;
        s.transition.active=true;s.transition.requested=true;
        CHECK(s.toggleOrbit(true));
        auto change=orbitInput(horizontal,vertical);
        CHECK(s.turn(change.yaw,change.pitch));
        CHECK(close(s.orbit->pitch,std::clamp(pitch-vertical,-90.f,90.f)));
        CHECK(close(std::remainder(s.orbit->yaw-yaw-horizontal,360.f),0.f));
        CHECK(s.toggleOrbit(false) && s.release && !s.orbit);
        auto back=orbitRelease(s.look,*s.release);
        CHECK(close(pitch-back.pitch,s.release->pitch));
        CHECK(std::abs(back.yaw)<=180.f && close(std::remainder(yaw+back.yaw-s.release->yaw,360.f),0.f));
    }
}

void frame() {
    Frame f;
    f.offset={4.f,5.f};
    f.orbit=true;
    f.freeView.store({10.f,20.f});
    CHECK(f.target({0.f,0.f}).pitch==25.f);
    f.freeView.store({45.f,86.f});
    CHECK(f.target({0.f,0.f}).pitch==90.f);
    CHECK(f.target({0.f,0.f}).yaw==49.f);
    f.orbit=false;
    CHECK(f.target({12.f,12.f}).pitch==17.f);
    CHECK(!f.recent(20));
    f.rendered=Snapshot{{V(1),V(0,0,1)},V(2),20};
    CHECK(!f.recent(19));
    CHECK(f.recent(20));
    CHECK(f.recent(21));
    CHECK(f.recent(24));
    CHECK(!f.recent(25));
    std::thread input([&] {
        for (int i=0;i<10000;++i) f.freeView.store({float(i),-float(i)});
    });
    bool coherent=true;
    for (int i=0;i<10000;++i) {
        auto pair=f.freeView.load();
        if (pair.yaw!=45.f && pair.yaw+pair.pitch!=0.f) coherent=false;
    }
    input.join();
    CHECK(coherent);
}

void timing() {
    Frame f;
    auto begin=Lens{1.f,2.f,3.f,60.f},end=Lens{-2.f,-1.f,7.f,89.f};
    for (float interval:{.01f,.025f,.05f,.1f}) {
        f.interval=interval;
        auto current=mix(begin,end,response(12.f,interval));
        current.fov=end.fov;
        f.output={begin,current,.15f,recover(.15f,1.f,interval),false};
        for (int frame=0;frame<=100;++frame) {
            auto alpha=float(frame)/100.f;
            auto actual=f.at(alpha);
            auto direct=mix(begin,end,1.f-std::exp(-12.f*interval*alpha));
            CHECK(close(direct.x,actual.current.x));
            CHECK(close(direct.y,actual.current.y));
            CHECK(close(direct.depth,actual.current.depth));
            CHECK(close(std::lerp(begin.fov,end.fov,alpha),actual.current.fov));
            CHECK(close(std::lerp(.15f,1.f,1.f-std::exp(-7.f*interval*alpha)),actual.fraction));
            f.output.moving=true;
            CHECK(close(f.output.at(alpha).depth,f.at(alpha).current.depth));
            f.output.moving=false;
        }
    }
    CHECK(close(fractionOfStep(12.f,0,.2f),.2f));
    CHECK(close(fractionOfStep(12.f,.05f,.5f),.5744425f));
}

int main() {
    signs();
    frame();
    timing();
    std::cout<<checks<<" orbit and camera response checks passed\n";
}
