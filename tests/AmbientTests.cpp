#include "MovesController.h"
#include "MovesAmbientSensor.h"
#include <cassert>
#include <fstream>
#include <iostream>
using namespace punchy_moves;

int main() {
    ambient::Scan scan{};
    assert(scan.due(1,10));
    scan={101,true,true};
    assert(!scan.due(101,10) && !scan.due(110,10) && scan.due(111,10) && scan.due(90,10));
    assert(scan.inRange(0,-12,0,12) && !scan.inRange(1,12,0,12));
    assert(scan.inRange(-6,6,6,12) && !scan.inRange(8,8,8,12));

    std::ifstream file("animations.bundle",std::ios::binary);
    if (!file) {std::cout<<"PASS scan bounds. SKIP private ambient clip checks.\n";return 0;}
    std::string data;std::getline(file,data);
    auto pack=parse(data);
    Sample s;
    Controller control;
    auto const& state=control.state();
    auto reset=[&] {control.reset();s={};};
    unsigned steps{};
    auto tick=[&](int n=1) {
        Pose out{};
        while (n--) {
            ++s.tick;++steps;
            out=control.pose(pack,s,1);
            assert(out.authored.any());
            for (auto& v:out.value) for (double x:v) assert(std::isfinite(x));
            assert(out.value==control.pose(pack,s,1).value);
        }
        return out;
    };
    auto baseline=tick(20);
    reset();s.nausea=true;
    assert(tick(20).value!=baseline.value && state.statusIdle=="legacy_review_dizzy_idle");
    s.forward=.15;tick(5);assert(state.statusIdle.empty());
    s.forward=0.;s.flying=true;tick(5);assert(state.statusIdle.empty());

    reset();s.freezing=.049f;tick();assert(state.shiver.empty());
    s.freezing=.05f;s.emote="shuuba_dance";tick();
    assert(state.shiver=="cold" && state.emote.empty());
    s.emote.clear();tick(106);assert(state.shiver.empty());
    s.freezing=.02f;tick();s.freezing=.7f;tick();assert(state.shiver.empty());
    s.freezing=.01f;tick();s.freezing=.052f;s.forward=.07;
    tick();assert(state.shiver=="cold");
    s.dimension=2;s.freezing=0;tick();assert(state.shiver.empty());

    reset();s.temperature=.151f;tick();assert(state.biome.empty());
    s.temperature=.15f;s.forward=.06;
    int until{};
    do {tick();++until;assert(state.biome=="cold_effect");}
    while (state.shiver.empty() && until<562);
    assert(until>=240 && until<=560 && state.shiver=="cold");
    s.temperature=.9f;tick();assert(state.biome.empty());
    for (int i=0;i<8;++i) {
        reset();s.temperature=-.5f;
        switch(i) {
        case 0:s.gliding=true;break;
        case 1:s.climbing=true;break;
        case 2:s.crawling=true;break;
        case 3:s.fence=true;break;
        case 4:s.wading=true;break;
        case 5:s.swimming=true;break;
        case 6:s.flying=true;break;
        case 7:s.dive.inLava=true;break;
        }
        tick();assert(state.biome.empty());
    }

    reset();std::string_view prior;
    for (int round=0;round<3;++round) {
        int wait{};
        do {tick();++wait;} while (state.ambient.empty() && wait<302);
        assert(wait>=160 && wait<=300 && state.ambient!=prior);
        prior=state.ambient;
        assert(prior=="idle_event_one_backup" || prior=="idle_event_two_backup");
        if (round<2) {
            int playing{};
            do {tick();++playing;} while (!state.ambient.empty() && playing<85);
            assert(playing>=55 && playing<85);
        }
    }
    s.directionMagnitude=.1;tick();assert(state.ambient.empty());
    s.directionMagnitude=0.;tick(159);assert(state.ambient.empty());

    for (int i=0;i<7;++i) {
        reset();s.jukebox=true;
        tick(19);assert(state.ambient.empty());
        tick();assert(state.ambient=="butt_wiggle");tick(10);
        switch(i) {
        case 0:s.jukebox=false;break;
        case 1:s.right=.07;tick(19);assert(!state.ambient.empty());break;
        case 2:s.attack=true;tick();s.attack=false;tick(15);assert(!state.ambient.empty());s.attack=true;break;
        case 3:s.mining=true;tick(15);s.mining=false;tick();assert(!state.ambient.empty());s.mining=true;break;
        case 4:s.grounded=false;s.vertical=.32;tick();s.grounded=true;s.vertical=0;tick(14);
               assert(!state.ambient.empty());s.grounded=false;s.vertical=.32;break;
        case 5:s.emote="shuuba_dance";tick();assert(state.ambient.empty() && state.emote=="shuuba_dance");continue;
        case 6:s.foreign=true;assert(control.pose(pack,s,1).authored.none() && state.ambient.empty());continue;
        }
        tick(11);assert(state.ambient.empty());
    }
    std::cout<<"PASS six ambient clips, cold latch, idle alternatives and music tolerance over "<<steps<<" ticks.\n";
}
