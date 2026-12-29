#pragma once
#include <algorithm>
#include <cmath>

namespace punchy_moves::dive {
struct Input {
    // Distances from the feet to the first fluid surface. Negative means
    // nothing in range, obstructed or not loaded by this client.
    double water{-1.}, lava{-1.}, vertical{};
    bool inWater{}, inLava{}, clear{}, traversal{}, jump{}, sneak{};
};
struct Point { double x,y,z; };
enum class Cell { Air, Water, Lava, Obstacle };
struct Surface { Cell kind; double height{}; bool source{}; };
enum class Crossing { Open, Blocked, DeepWater };

// Follow the center of the feet with the same 40-tick prediction horizon as
// WaterDiveGeometry. An obstruction or shallow pool invalidates the entry.
template<class Sweep>
bool trajectory(Point start,Point v,Sweep&& sweep) {
    if (!(v.y<0.) || !std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
    for (unsigned tick=0;tick<40;++tick) {
        Point end{start.x+v.x,start.y+v.y,start.z+v.z};
        auto hit=sweep(start,end);
        if (hit!=Crossing::Open) return hit==Crossing::DeepWater;
        start=end;
        v.y=(v.y-.08)*.98;
    }
    return false;
}
template<class Lookup>
bool deep(int x,int y,int z,Lookup&& cell) {
    for (int i=0;i<2;++i) {
        auto c=cell(x,y-i,z);
        if (c.kind!=Cell::Water || !c.source) return false;
    }
    return true;
}
template<class Lookup>
void below(Input& in,Point feet,Lookup&& cell) {
    int x=int(std::floor(feet.x)),y=int(std::floor(feet.y-.01)),z=int(std::floor(feet.z));
    for (unsigned i=0;i<48;++i,--y) {
        auto c=cell(x,y,z);
        if (c.kind==Cell::Air) continue;
        double distance=std::max(0.,feet.y-(y+c.height));
        if (c.kind==Cell::Water) in.water=distance;
        if (c.kind==Cell::Lava) in.lava=distance;
        return;
    }
}
enum class Variant { None, Dive, Cannonball, Belly };
struct Entry {
    Variant variant{};
    bool looping{}, tucked{}, previousWater{}, exitLocked{}, lavaBelow{}, swimming{};
    unsigned grace{};
    double airTime{}, clipTime{}, loopTime{};
    void end() {
        variant=Variant::None;
        looping=tucked=false;
        airTime=clipTime=loopTime=0.;
    }
    template<class S,class R>
    void advance(S const& s,R const& rules,double dt,double length) {
        auto const& in=s.dive;
        if (in.traversal || s.climbing) grace=4;
        else if (grace) --grace;
        bool previous=previousWater;
        previousWater=in.inWater;
        if (in.inWater || previous || in.inLava) exitLocked=true;
        else if (s.grounded) exitLocked=false;
        bool free=!s.climbing && !s.crawling && !s.flying && !s.gliding && s.riding.empty() && !in.inLava;
        if (!in.inWater || !free) swimming=false;
        bool eligible=free && !previous && !s.grounded && !exitLocked && !grace;
        // The 1.1d host exposes the lava probe to Expressions. Its private
        // beginLavaDive routine has no call site.
        lavaBelow=eligible && variant==Variant::None && in.lava>=0. && std::isfinite(in.lava) &&
            in.lava+std::max(0.,s.fallDistance)>=std::max(.5,rules.number("lava_dive","trigger_distance",3.));
        if (!free) { end();return; }
        if (variant==Variant::None) {
            if (!eligible || lavaBelow || !std::isfinite(in.vertical) || !(in.vertical<-.385) || !in.clear ||
                !std::isfinite(in.water) || in.water<std::max(6.,rules.number("water_dive","trigger_distance",6.)) ||
                !rules.clip("water_dive","air")) return;
            variant=Variant::Dive;
        }
        if (in.inWater) {
            if (!looping) { looping=true;loopTime=0.; }
            if (loopTime>=length || s.directionMagnitude>.01 || in.jump!=in.sneak) {
                end();swimming=true;
            } else loopTime+=dt;
            return;
        }
        if (looping || s.grounded || !std::isfinite(in.vertical) || !(in.vertical<0.) || !in.clear) { end();return; }
        if (!tucked && (s.crouch || in.sneak)) {
            tucked=true;
            bool early=airTime<=std::max(0.,rules.number("water_dive","sneak_window_seconds",.3))+1.e-7;
            if (rules.clip("water_dive",early?"sneak_air":"late_sneak_air")) {
                variant=early?Variant::Cannonball:Variant::Belly;
                clipTime=0.;
            }
        }
        airTime+=dt;
        clipTime+=dt;
    }
    char const* air() const {
        return variant==Variant::Cannonball?"sneak_air":variant==Variant::Belly?"late_sneak_air":"air";
    }
    char const* loop() const {
        return variant==Variant::Cannonball?"sneak_loop":variant==Variant::Belly?"late_sneak_loop":"loop";
    }
};
} // namespace punchy_moves::dive
