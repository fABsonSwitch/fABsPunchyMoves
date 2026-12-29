#include "MovesClimb.h"
#include "RigFixtures.h"
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace punchy_moves;
namespace c=punchy_moves::climb;
namespace r=punchy_moves::body::rig;
unsigned checks{};
#define CHECK(x) do { ++checks; if (!(x)) { std::cerr<<"Climb check failed at "<<__LINE__<<" "<<#x<<"\n"; std::exit(1); } } while(0)

static void directions() {
    CHECK(c::ladder(2)==0 && c::ladder(3)==180 && c::ladder(4)==-90 && c::ladder(5)==90);
    CHECK(!c::ladder(-1) && !c::ladder(0) && !c::ladder(1) && !c::ladder(6));
    CHECK(c::nearest({},.1,.3,-37)==-37);
    CHECK(c::nearest({1,1,1,1},.5,.5,-37)==180);
    CHECK(c::nearest({1,1,1,1},.5,.5,-90)==-90);
    CHECK(c::nearest({1,1,1,1},.5,.5,-180)==180);
    CHECK(c::nearest({1,1,1,1},.46,.40,90)==90);
    CHECK(c::nearest({1,1,1,1},.48,.40,90)==180);
    CHECK(c::nearest({1,1,1,1},.98,.40,90)==-90);
    CHECK(c::nearest({1,1,1,1},.22,.98,90)==0);
    CHECK(c::nearest({1,1,1,1},-.01,.27,-90)==90);
    CHECK(c::interpolate(179,-179,.5f)==180);
    CHECK(c::interpolate(-179,179,.5f)==-180);
}
static void timing() {
    c::State state;
    CHECK(!state.active() && !state.offset(.5f));
    constexpr float expected[]{0,.05792f,.31744f,.68256f,.94208f,1};
    for (int i=1;i<=5;++i) {
        state.advance(1,0,0,0,90.f);
        CHECK(state.active());
        CHECK(std::abs(state.offset(0.f)-90.f*expected[i-1])<.0001f);
        CHECK(std::abs(state.offset(1.f)-90.f*expected[i])<.0001f);
        auto prior=state.offset(.5f);
        state.advance(0,10,10,5,-90.f);
        CHECK(state.offset(.5f)==prior);
    }
    state.advance(5,175,179,0,-179.f);
    CHECK(std::abs(state.offset(1)-2.f)<.0001f);
    for (int i=4;i>=0;--i) {
        state.advance(1,0,0,90,{});
        CHECK(std::abs(state.offset(1.f)-90.f*expected[i])<.0001f);
    }
    state.advance(12,0,0,0,-90.f);
    CHECK(state.offset(1.f)==-90);
    state.advance(1,0,0,0,std::numeric_limits<float>::quiet_NaN());
    CHECK(!state.active() && !state.offset(1.f));
}
static void transforms() {
    for (auto input:fixtures::skeletons()) for (auto angle:{-180.f,-90.f,-25.f,0.f,90.f,164.f}) {
        Pose pose;
        pose.set(slot(Bone::Root,Component::Rotation),{22,17,-14});
        pose.set(slot(Bone::Body,Component::Rotation),{15,-7,16});
        pose.set(slot(Bone::Head,Component::Rotation),{30,5,0});
        pose.set(slot(Bone::LeftArm,Component::Rotation),{30,15,0});
        pose.set(slot(Bone::RightItem,Component::Position),{2,-3,4});
        auto layout=r::identify(input,fixtures::hierarchy);
        input[layout.index[r::Head]].live[4]=45.f;
        auto result=r::solve(input,fixtures::hierarchy,pose,true);
        CHECK(result.layout.kind!=r::Kind::None);
        auto rotationOf=[&](r::Part p) { return r::read(result.target[p]).rot; };
        auto orientation=[&](r::Part p) {
            auto head=rotation::multiply(rotationOf(r::Body),rotationOf(p));
            return rotation::multiply(rotationOf(r::Root),rotation::multiply(rotationOf(r::Waist),head));
        };
        auto before=orientation(r::Head);
        auto arm=orientation(r::LeftArm);
        auto expected=rotation::multiply(rotation::quat({0,angle,0}),arm);
        auto prior=result;
        c::apply(result,input,angle);
        CHECK(std::abs(rotation::dot(orientation(r::Head),before))>.999999);
        CHECK(std::abs(rotation::dot(orientation(r::LeftArm),expected))>.999999);
        CHECK(!result.write[r::RightItem] && !result.write[r::LeftItem]);
        for (unsigned i=0;i<r::Count;++i) if (i!=r::Root && i!=r::Head)
            CHECK(result.target[i]==prior.target[i] && result.write[i]==prior.write[i]);
    }
}
int main() {
    directions();
    timing();
    transforms();
    std::cout<<"PASS "<<checks<<" climbing directions, visual turn and saved head and socket checks\n";
}
