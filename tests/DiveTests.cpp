#include "MovesController.h"
#include <cstdlib>
#include <fstream>
#include <iostream>

using namespace punchy_moves;
using namespace punchy_moves::dive;
static int checks;
#define CHECK(v) do { ++checks; if (!(v)) { std::cerr<<"failed line "<<__LINE__<<" "<<#v<<"\n";std::exit(1); } } while (false)

static void geometry() {
    Input in;
    auto column=[](int x,int y,int z) -> Surface {
        if (x!=-1 || z!=2) return {Cell::Obstacle};
        if (y<=3) return {Cell::Water,8./9.,y>1};
        return {Cell::Air};
    };
    Point feet{-.2,10.,2.2};
    below(in,feet,column);
    CHECK(std::abs(in.water-(6.+1./9.))<1.e-6 && in.lava<0.);
    CHECK(deep(-1,3,2,column));
    CHECK(!deep(-1,2,2,column));
    CHECK(!deep(-1,4,2,column));
    CHECK(!deep(-2,3,2,column));
    in={};
    below(in,{-.2,52.,2.2},column);
    CHECK(in.water<0.);
    below(in,{-.2,51.,2.2},column);
    CHECK(in.water>47.);
    in={};
    below(in,feet,[](int,int y,int)->Surface { return y==8?Surface{Cell::Obstacle}:Surface{Cell::Lava,.8,true}; });
    CHECK(in.lava>0. && in.water<0.);
    in={};
    below(in,feet,[&](int x,int y,int z) { return y==7?Surface{Cell::Obstacle}:column(x,y,z); });
    CHECK(in.lava<0. && in.water<0.);
    int sweeps=0;
    auto pass=[&](Point a,Point b) {
        ++sweeps;
        if (sweeps==2) CHECK(std::abs((b.y-a.y)-(-.5-.08)*.98)<1.e-7);
        return b.y<3.9?Crossing::DeepWater:Crossing::Open;
    };
    CHECK(trajectory(feet,{.1,-.5,0},pass) && sweeps>3);
    CHECK(!trajectory(feet,{0,.4,0},pass));
    CHECK(!trajectory(feet,{0,-.4,0},[](Point,Point) { return Crossing::Blocked; }));
    sweeps=0;
    CHECK(!trajectory(feet,{0,-.4,0},[&](Point,Point) { ++sweeps; return Crossing::Open; }));
    CHECK(sweeps==40);
}

static Sample falling() {
    Sample s;
    s.actor=1;s.grounded=false;s.vertical=-.4;s.fallDistance=4;
    s.dive.water=6;s.dive.vertical=-.4;s.dive.clear=true;
    return s;
}
static void events(Bundle const& b) {
    movement::Rules rules(b);
    Entry e;
    Sample s;
    auto step=[&](int n=1) {
        for (int i=0;i<n;++i) e.advance(s,rules,.05,.9375);
    };
    s=falling();s.dive.water=5.999;step();
    CHECK(e.variant==Variant::None);
    s.dive.water=6.;s.dive.vertical=-.385;step();
    CHECK(e.variant==Variant::None);
    s.dive.vertical=-.386;s.dive.clear=false;step();
    CHECK(e.variant==Variant::None);
    s.dive.clear=true;s.dive.traversal=true;step();
    CHECK(e.grace==4 && e.variant==Variant::None);
    s.dive.traversal=false;step(3);
    CHECK(e.variant==Variant::None);
    step();
    CHECK(e.variant==Variant::Dive);
    s.dive.water=3;step(5);
    CHECK(e.variant==Variant::Dive);
    s.dive.sneak=true;step();
    CHECK(e.variant==Variant::Cannonball);
    s.dive.sneak=false;step(5);s.dive.sneak=true;step();
    CHECK(e.variant==Variant::Cannonball);
    s.dive.sneak=false;s.dive.inWater=true;step();
    CHECK(e.looping && !e.swimming);
    step(18);
    CHECK(e.looping && !e.swimming);
    step();
    CHECK(!e.looping && e.swimming);
    s=falling();step(6);
    CHECK(e.variant==Variant::None && e.exitLocked);
    s.grounded=true;step();
    CHECK(!e.exitLocked);
    s=falling();step(7);s.crouch=true;step();
    CHECK(e.variant==Variant::Belly);
    s.dive.clear=false;step();
    CHECK(e.variant==Variant::None);
    s=falling();step();s.dive.inWater=true;s.dive.jump=true;step();
    CHECK(e.swimming && !e.looping);
    e={};s=falling();step();s.dive.inWater=true;s.directionMagnitude=.1;step();
    CHECK(e.swimming && !e.looping);
    e={};s=falling();step();s.gliding=true;step();
    CHECK(e.variant==Variant::None);
    e={};s=falling();step();s.riding="minecraft:boat";step();
    CHECK(e.variant==Variant::None);
    e={};s=falling();s.dive.water=-1;s.dive.lava=2;s.fallDistance=.9;step();
    CHECK(!e.lavaBelow);
    s.fallDistance=1;step();
    CHECK(e.lavaBelow && e.variant==Variant::None);
    s.dive.inLava=true;step();
    CHECK(!e.lavaBelow && e.exitLocked);
}

static void playback(Bundle const& b) {
    Controller c;
    Sample s;
    Pose p;
    auto step=[&](int n=1) {
        for (int i=0;i<n;++i) {
            ++s.tick;
            p=c.pose(b,s,1.f);
            if (!s.foreign) {
                CHECK(p.authored.any());
                for (auto const& v:p.value) for (double x:v) if (!std::isfinite(x)) std::exit(1);
            }
        }
    };
    auto const& state=c.state();
    s=falling();step(8);
    CHECK(state.locomotion=="dive" && state.transition=="dive_loop");
    CHECK(state.fall==0. && state.landing==0.);
    CHECK(c.pose(b,s,1.f).value==p.value);
    s.dive.sneak=true;step(4);
    CHECK(state.locomotion=="belly_flop" && state.transition=="belly_loop");
    s.dive.sneak=false;s.dive.inWater=true;step();
    CHECK(state.locomotion=="belly_loop");
    s.directionMagnitude=.5;s.forward=.15;s.vertical=0;s.swimming=true;step();
    CHECK(state.locomotion=="swimming_overwater");
    s.underwater=true;step(13);
    CHECK(state.locomotion=="swimming_underwater");
    s=falling();s.crouch=true;step();
    CHECK(state.locomotion=="cannonball" && state.transition=="cannonball_loop");
    s.dive.clear=false;s.fallDistance=7.;step();
    CHECK(state.locomotion=="free_fall" && state.fall>0.);
    s=falling();s.actor=42;step();s.foreign=true;step();
    CHECK(p.authored.none() && state.steps==0);
    s.foreign=false;s.dive.clear=false;step();
    CHECK(state.locomotion!="dive" && state.transition.empty());
    s=falling();step(4);s.dive.inWater=true;step(20);
    CHECK(!state.locomotion.starts_with("swimming_"));
    s.swimming=true;s.underwater=true;step();
    CHECK(state.locomotion=="swimming_underwater");
    s.swimming=false;s.underwater=false;s.grounded=true;step();
    CHECK(!state.locomotion.starts_with("swimming_"));
}
int main(int argc,char** argv) {
    geometry();
    if (argc>1) {
        std::ifstream input(argv[1],std::ios::binary);
        std::string raw{std::istreambuf_iterator<char>(input),{}};
        auto bundle=parse(raw);
        events(bundle);
        playback(bundle);
        bundle.compat["defaults"]["animations"].erase("water_dive");
        Entry e;
        e.advance(falling(),movement::Rules(bundle),.05,.9375);
        CHECK(e.variant==Variant::None);
    }
    std::cout<<checks<<" dive checks passed\n";
}
