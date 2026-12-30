#include "MovesAim.h"
#include "MovesCameraState.h"
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <cstdlib>

namespace a=punchy_moves::camera::aim;
namespace d=punchy_moves::camera::detail;
using V=a::Point;
using Point=std::optional<V>;
using enum a::Choice;
int checks=0;
#define CHECK(expr) do { ++checks; if (!(expr)) { std::cerr<<"failed "<<__LINE__<<" "<<#expr<<"\n"; std::exit(1); } } while (0)
bool near(V x,V y,float tolerance=.0001f) { return glm::length(x-y)<tolerance; }

void projection() {
    V world{-9,60,8};
    for (float pitch:{-90.f,-45.f,0.f,60.f,90.f})
    for (float yaw:{-170.f,-95.f,0.f,90.f,180.f})
    for (float fov:{30.f,70.f,110.f})
    for (float aspect:{.8f,1.f,1.78f,2.4f})
    for (float bob:{0.f,.02f}) {
        d::Axes axes({yaw,pitch});
        glm::mat4 view=glm::transpose(glm::mat4(axes.basis()));
        view=glm::translate(view,V(bob,-bob,0));
        auto projection=glm::perspective(glm::radians(fov),aspect,.05f,250.f);
        projection[2][0]=bob;
        projection[2][1]=-bob;
        auto ray=a::unproject(view,projection);
        CHECK(ray.has_value());
        CHECK(near(ray->origin,V(-bob,bob,0)));
        CHECK(std::abs(glm::length(ray->forward)-1.f)<.00001f);
        if (!bob) CHECK(near(ray->forward,axes.forward));
        auto pick=a::rendered({world,axes.forward},world,ray);
        CHECK(near(pick.origin,world+ray->origin));
        for (float t:{.1f,1.f,9.f}) {
            auto center=projection*view*glm::vec4(pick.origin-world+pick.forward*t,1);
            CHECK(center.w>0 && std::hypot(center.x/center.w,center.y/center.w)<.0002f);
        }
    }
    CHECK(!a::unproject(glm::mat4(0.f),glm::mat4(0.f)));
    CHECK(!a::unproject(glm::mat4(1.f),glm::mat4(1.f)));
    CHECK(!a::unproject(glm::mat4(1.f),glm::mat4(d::infinity)));
    a::Ray fallback{world,V(0,0,1)};
    auto stale=a::rendered(fallback,{0,1,0},a::Ray{V(0),V(0,0,-1)});
    CHECK(near(stale.origin,world) && near(stale.forward,fallback.forward));
    auto absolute=a::rendered(fallback,world,a::Ray{world+V(.03f),fallback.forward});
    CHECK(near(absolute.origin,world+V(.03f)));
}

void reach() {
    V eye{0,0,0},start{1,0,-3},forward{0,0,1};
    auto scan=a::scan({start,forward},eye,{4.5f,3});
    CHECK(scan && near(scan->to,start+forward*(5.5f+std::sqrt(10.f))));
    V block{1,0,3},entity{1,0,2};
    auto result=[&](Point tile,Point actor,bool visible,Point collider) {
        return a::choose(*scan,tile,actor,[&](V from,V end) {
            CHECK(tile && near(from,eye) && near(end,*tile+glm::normalize(*tile-eye)*.01f));
            return visible;
        },[&](V from,V end) {
            CHECK(actor && near(from,eye) && near(end,*actor));
            return collider;
        });
    };
    CHECK(result({},{},false,{})==Miss);
    CHECK(result(block,{},true,{})==Block);
    CHECK(result(block,{},false,{})==Miss);
    CHECK(result(block,entity,true,{})==Entity);
    CHECK(result(block,entity,false,{})==Entity);
    CHECK(result(block,entity,true,V(1,0,1))==Block);
    CHECK(result(block,entity,true,V(1,0,1.99999f))==Entity);
    CHECK(result(block,entity,true,V(1,0,1.9999f))==Block);
    CHECK(result(block,block,true,{})==Block);
    CHECK(result(V(1,0,1),entity,false,{})==Miss);
    CHECK(result(V(1,0,1),entity,true,{})==Block);
    CHECK(result(V(1,0,5),V(1,0,4),true,{})==Miss);
    CHECK(result(block,V(1,0,2.99f),true,{})==Block);
    scan=a::scan({{0,0,-8},forward},eye,{4.5f,3});
    CHECK(result(V(0,0,4.5f),{},true,{})==Block);
    CHECK(result(V(0,0,4.501f),{},true,{})==Miss);
    CHECK(result({},V(0,0,3),true,{})==Entity);
    CHECK(result({},V(0,0,3.001f),true,{})==Miss);
    CHECK(!a::scan({start,V(0)},eye,{5,3}));
    CHECK(!a::scan({start,V(d::infinity)},eye,{5,3}));
    CHECK(!a::scan({start,forward},eye,{0,3}));
    CHECK(!a::scan({start,forward},eye,{4,d::infinity}));
    CHECK(!a::scan({start,forward},V(40),{4,3}));
}

void nativeRanges() {
    // In the Creative client, both HitDetectSystem fields can carry 1000
    // while LocalPlayer reports an actual pick range of 5.7 blocks.
    auto limit=a::reach(1000.f,1000.f,5.7f);
    CHECK(limit.block==5.7f && limit.entity==5.7f);
    a::Ray ray{{0,0,-2.5f},{0,0,1}};
    auto test=a::scan(ray,V(0),limit);
    CHECK(test && near(test->to,{0,0,6.7f}));
    auto result=[&](Point tile,Point actor) {
        return a::choose(*test,tile,actor,[](V,V){return true;},[](V,V)->Point{return {};});
    };
    CHECK(result(V(0,0,5.7f),{})==Block);
    CHECK(result(V(0,0,5.71f),{})==Miss);
    CHECK(result({},V(0,0,5.7f))==Entity);
    CHECK(result({},V(0,0,5.71f))==Miss);
    auto shorter=a::reach(4.5f,3.f,5.7f);
    CHECK(shorter.block==4.5f && shorter.entity==3.f);
    auto mixed=a::reach(1000.f,3.f,4.5f);
    CHECK(mixed.block==4.5f && mixed.entity==3.f);
    for (float bad:{-1.f,0.f,d::infinity,std::numeric_limits<float>::quiet_NaN()}) {
        auto disabled=a::reach(1000.f,1000.f,bad);
        CHECK(!a::scan(ray,V(0),disabled));
    }
}

void owners() {
    // Before camera setup on this tick, do not restart picking from
    // the player's eye. A still-valid rendered ray takes precedence.
    a::Snapshot captured{{V(-2,1,-3),V(0,0,1)},V(0),20};
    int calls=0;
    auto current=[&] { ++calls;return a::Ray{V(-1,0,-2),V(1,0,0)}; };
    CHECK(a::forPick(captured,21,V(0),current).origin==captured.ray.origin && !calls);
    CHECK(a::forPick({},21,V(0),current).origin==V(-1,0,-2) && calls==1);
    CHECK(a::forPick(captured,22,V(0),current).forward==V(1,0,0) && calls==2);
    CHECK(a::forPick(captured,20,V(4,0,0),current).origin==V(-1,0,-2) && calls==3);
    for (int flags=0;flags<128;++flags)
        CHECK(a::eligible(flags&1,flags&2,flags&4,flags&8,flags&16,flags&32,flags&64)==(flags==6));
    CHECK(a::current(40,40,V(0),V(0)));
    CHECK(a::current(40,41,V(0),V(1)));
    CHECK(!a::current(40,42,V(0),V(0)));
    CHECK(!a::current(40,39,V(0),V(0)));
    CHECK(!a::current(40,40,V(0),V(10)));
    CHECK(!a::current(40,40,V(0),V(d::infinity)));
}

int main() {
    projection();
    reach();
    nativeRanges();
    owners();
    std::cout<<checks<<" shoulder selection checks passed\n";
}
