#include "MovesCameraState.h"
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace cam=punchy_moves::camera;
namespace d=cam::detail;
using punchy_moves::Sample;
using punchy_moves::Bundle;
using punchy_moves::Document;
using d::V;
int count=0;
#define CHECK(expr) do { ++count; if (!(expr)) { std::cerr<<"failed at "<<__LINE__<<" "<<#expr<<"\n"; std::exit(1); } } while (0)
bool close(float a,float b,float eps=.0001f) { return std::abs(a-b)<eps; }

// Home keeps Bedrock in rear view through the transition. Local mesh
// overlays must use the body's close mask until first person takes over.
static void overlayTransitions() {
    d::Transition t;
    const d::Lens configured{1.17f,-.11f,2.5f,70.f};
    int view=0;
    for (bool enter:{true,false}) {
        bool near=false,far=false;
        for (int n=0;n<22;++n) {
            view=t.update(view,false,enter,n==0?std::optional<bool>{enter}:std::nullopt,
                          false,configured,configured,.05f);
            if (view==0) { CHECK(!t.active && !enter);break; }
            CHECK(view==1 && t.active);
            auto l=t.lens(70.f);
            d::Output o{l,l,1,1,t.moving()};
            if (l.depth<.58f) { CHECK(o.hide(1,.6f));near=true; }
            if (l.depth>2.f) { CHECK(!o.hide(1,.6f));far=true; }
        }
        CHECK(near && far);
    }
    CHECK(view==0);
    CHECK(t.update(0,false,true,true,false,configured,configured,.05f)==1);
    CHECK(t.update(2,true,true,std::nullopt,false,configured,configured,.05f)==2);
    CHECK(!t.active && t.manual);
}


static void transitions() {
    overlayTransitions();
    Sample sample;
    sample.actor=7;
    cam::Settings settings;
    d::State s;
    CHECK(!s.toggle().has_value());
    s.bind(sample,123);
    CHECK(s.perspective(sample,settings,0,.05f)==0);
    CHECK(!s.transition.active);
    CHECK(s.perspective(sample,settings,1,.05f)==1);
    CHECK(s.transition.manual && !s.transition.active);
    CHECK(s.toggle()==true);
    CHECK(s.perspective(sample,settings,1,.05f)==1 && s.transition.active);
    CHECK(s.transition.lens(95).x==0 && s.transition.lens(95).y==0 && s.transition.lens(95).fov==95);
    for (int i=1;i<9;++i) s.perspective(sample,settings,1,.05f);
    auto half=s.transition.lens(95);
    CHECK(close(half.depth,1.25f));
    CHECK(close(half.x,1.17f*d::smooth(.5f,.18f)));
    CHECK(close(half.y,-.11f*d::smooth(.5f,.12f)));
    CHECK(close(half.fov,std::lerp(95.f,70.f,d::smooth(.5f,.3f))));
    for (int i=9;i<18;++i) s.perspective(sample,settings,1,.05f);
    CHECK(s.transition.amount==1 && !s.transition.moving());
    CHECK(!s.toggleOrbit(false));
    s.look={175,5};
    CHECK(s.toggleOrbit(true) && s.turn(15,105));
    CHECK(s.orbit->yaw==-170 && s.orbit->pitch==90);
    CHECK(!s.turn(d::infinity,5));
    CHECK(s.toggleOrbit(true) && !s.orbit && s.release->pitch==90);
    CHECK(!s.turn(10,0));
    CHECK(s.toggleOrbit(true));
    s.suspend();
    CHECK(!s.orbit && !s.release && !s.ready);
    CHECK(!s.toggle().has_value());
    s.perspective(sample,settings,1,.05f);
    CHECK(s.transition.active && s.transition.requested);
    settings.enabled=*s.toggle();
    CHECK(!settings.enabled);
    for (int i=0;i<14;++i) CHECK(s.perspective(sample,settings,1,.05f)==1);
    CHECK(s.transition.active && !s.transition.requested);
    CHECK(s.perspective(sample,settings,1,.02f)==0);
    CHECK(!s.transition.active);
    settings.enabled=true;
    s.command=true;
    CHECK(s.perspective(sample,settings,0,.05f)==1);
    CHECK(s.perspective(sample,settings,2,.05f)==2);
    CHECK(!s.transition.active && s.transition.manual);
    s.command=true;
    CHECK(s.perspective(sample,settings,2,.05f)==1);
    s.manual();
    CHECK(s.perspective(sample,settings,1,.05f)==1 && !s.transition.active);
    CHECK(s.toggle()==true);
    sample.dimension=1;
    s.bind(sample,123);
    CHECK(!s.command && !s.transition.manual);
    s.perspective(sample,settings,1,.05f);
    CHECK(s.transition.active);
    sample.usingItem=true;
    sample.item="minecraft:spyglass";
    CHECK(s.perspective(sample,settings,1,.05f)==0 && s.transition.spyglass);
    CHECK(s.perspective(sample,settings,0,.05f)==0);
    sample.usingItem=false;
    CHECK(s.perspective(sample,settings,0,.05f)==1 && !s.transition.spyglass);
    sample.usingItem=true;
    CHECK(s.perspective(sample,settings,1,.05f)==0);
    s.manual();
    sample.usingItem=false;
    CHECK(s.perspective(sample,settings,0,.05f)==0);
    ++sample.actor;
    s.bind(sample,123);
    CHECK(!s.ready && !s.transition.active);
    s.perspective(sample,settings,1,.05f);
    s.bind(sample,432);
    CHECK(!s.ready && !s.transition.active);
    sample.tick=400;
    s.perspective(sample,settings,1,.05f);
    sample.tick=0;s.bind(sample,432);
    CHECK(!s.ready && !s.transition.active);
}

static void geometry() {
    d::Axes forward({0,0});
    auto standard=d::base({});
    CHECK(glm::length(forward.offset(standard)-V(-1.17f,-.11f,-2.5f))<.0001f);
    d::Axes turned({90,30});
    d::Axes up({-90,-90});
    for (auto target:{forward,turned,up}) {
        CHECK(close(glm::length(target.forward),1));
        CHECK(close(glm::dot(target.right,target.forward),0));
        CHECK(close(glm::dot(target.up,target.forward),0));
        auto shift=d::pivotShift(forward,target,standard,.7f);
        CHECK(glm::length(shift-forward.forward*4.f-target.offset(standard)*.7f)<.0001f);
        glm::mat4 view(glm::transpose(forward.basis()));
        view[3]=glm::vec4(.2f,.3f,.4f,1);
        auto changed=d::orient(view,forward,target);
        CHECK(changed[3]==view[3]);
        CHECK(glm::length(glm::mat3(changed)*target.forward-V(0,0,-1))<.0001f);
    }
    int calls=0;
    auto trace=[&](V a,V b)->std::optional<V> {
        ++calls;
        if (a.x<-.1f) return a+(b-a)*.25f;
        return {};
    };
    CHECK(close(d::clearance(V(0),forward,{0,0,2,70},trace),.21f));
    CHECK(calls==5);
    CHECK(d::recover(1,.2f,.016f)==.2f);
    CHECK(close(d::recover(.2f,1,.05f),1-.8f*std::exp(-.35f)));
    CHECK(d::recover(.5f,d::infinity,.05f)==0);
    d::Output o{{0,0,0,90},{0,0,2,70},.1f,1,true};
    CHECK(o.hide(.2f,.6f) && !o.hide(1,.6f));
    CHECK(close(o.at(.5f).fov,80));
    CHECK(close(o.travel(.5f),.55f));
    CHECK(!o.hide(.7f,.6f));
    // The default rear view clears the center between 350 and 400 ms.
    d::Transition t{};
    t.requested=true;
    t.active=true;
    t.target=d::base(cam::Settings{});
    for (int i=1;i<=18;++i) {
        t.amount=float(i)/18.f;
        auto lens=t.lens(70.f);
        d::Output frame{lens,lens,1.f,1.f,t.moving()};
        CHECK(frame.hide(1.f,.6f)==(i<=7));
        frame.moving=false;
        CHECK(!frame.hide(1.f,.6f));
    }
    d::Output side{{0,0,0,70},{.42f,0,.71f,70},1.f,1.f,true};
    CHECK(!side.hide(1.f,.6f));
    side.current.x=.1f;
    CHECK(side.hide(1.f,.6f));
    side.current.x=0.f;
    side.current.depth=1.f;
    CHECK(!side.hide(1.f,.6f));
    o.moving=false;o.fraction=0;
    CHECK(o.hide(1,.6f));
    cam::Settings settings;
    settings.horizontal=d::infinity;settings.depth=20;settings.vertical=-9;
    auto l=d::base(settings);
    CHECK(l.x==1.17f && l.depth==8 && l.y==-1.5f);
}

static void proximity(d::Profiles const& p) {
    // A flower in front of the player responds to the reticle. It should
    // not pull the physical camera into the back of the head.
    cam::Settings settings;
    settings.horizontal=settings.vertical=0.f;
    Sample s;
    d::State state;
    state.transition.active=state.transition.requested=true;
    state.transition.amount=1;
    int collisions=0,outlines=0;
    auto clear=[&](V,V)->std::optional<V> { ++collisions;return {}; };
    auto flower=[&](V a,V b)->std::optional<V> {
        ++outlines;
        CHECK(close(a.z,-2.5f) && close(b.z,6.7f));
        return V(0,0,.95f);
    };
    state.advance(p,s,settings,.05f,V(0),d::Axes({0,0}),70,false,V(-.3f),V(.3f),V(0),5.7f,clear,flower);
    CHECK(collisions==10 && outlines==1);
    CHECK(state.output.fraction==1.f && state.context.proximity.amount>0.f);
    auto sight=[&](float depth,float reach) {
        return d::proximitySight(V(0,.5f,-2.f),V(0,0,1),V(0),reach,V(-.3f),V(.3f),
            [&](V,V end)->std::optional<V> {
                CHECK(close(end.z,reach+std::sqrt(4.25f)-1.f));
                return V(0,.5f,depth);
            });
    };
    CHECK(!std::isfinite(sight(4.5f,4.5f)));
    CHECK(close(sight(4.5f,5.7f),std::hypot(.2f,4.2f)));
    CHECK(!std::isfinite(sight(5.7f,5.7f)));
    CHECK(!std::isfinite(sight(1,0)));
    CHECK(!std::isfinite(sight(1,d::infinity)));
}


static void rangedTiming() {
    using namespace std::chrono_literals;
    const auto start=d::State::Clock::time_point{}+10s;
    d::Profiles p;
    p.aiming={{0,0,2,85},4};
    p.throwable={{1,1,1,76},4};
    cam::Settings settings;
    Sample s;
    s.actor=10;
    d::State state;
    auto miss=[](V,V)->std::optional<V> { return {}; };
    auto step=[&](auto elapsed) {
        ++s.tick;
        state.bind(s,123);
        state.transition.active=state.transition.requested=true;
        state.transition.amount=1;
        state.perspective(s,settings,1,.05f);
        float before=state.context.ranged.amount;
        state.advance(p,s,settings,.05f,V(0),d::Axes({0,0}),70,false,V(-1),V(1),V(0),4.5f,
                      miss,miss,start+elapsed);
        return state.context.ranged.amount>before;
    };
    s.group="TRIDENT";s.attack=true;
    CHECK(!step(0ms));
    s.group="SPEAR";s.spearStart=start;
    CHECK(step(50ms));
    s.attack=false;s.spearStart.reset();s.group="SWORD";
    CHECK(step(100ms));
    settings.spearAndTridentCameraFix=false;
    CHECK(!step(200ms));
    settings.spearAndTridentCameraFix=true;
    CHECK(step(4s-1ns));
    CHECK(!step(4s));
    s.group="TRIDENT";s.usingItem=true;
    CHECK(step(4100ms));
    s.usingItem=false;
    CHECK(!step(4150ms));
    s.group="SPEAR";s.spearStart=start+5s;
    CHECK(step(5s));
    s.spearStart=start+8s;
    CHECK(step(8s));
    s.spearStart.reset();
    CHECK(step(9s));
    ++s.actor;
    CHECK(!step(9100ms));
    s.group="THROWABLE";s.chargedCrossbow=true;
    CHECK(step(10s) && state.context.ranged.last.lens.fov==85);
    s.chargedCrossbow=false;s.group="SHIELD";s.left=true;s.equipment.mainGroup="THROWABLE";
    CHECK(step(11s) && state.context.ranged.last.lens.fov==76);
    s.group="THROWABLE";s.equipment.mainGroup="SWORD";
    CHECK(!step(12s));
}

static void contexts(d::Profiles const& p) {
    proximity(p);
    cam::Settings settings;
    Sample s;
    d::Context c;
    c.update(p,settings,s,.05f,true,3);
    CHECK(c.onFence);
    s.grounded=false;
    c.update(p,settings,s,.05f,false,3);
    CHECK(c.onFence);
    s.grounded=true;
    c.update(p,settings,s,.05f,false,3);
    CHECK(!c.onFence);
    s.sprint=true;
    c.update(p,settings,s,.05f,false,.8f);
    CHECK(!c.proximity.amount);
    s.mining=true;
    c.update(p,settings,s,.05f,false,2.1f);
    CHECK(close(c.proximity.amount,1.f-std::exp(-.25f)));
    CHECK(c.miningHold==2.f);
    s.mining=false;
    for (int i=0;i<41;++i) c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(!c.miningHold);
    s.group="MAP";s.pitch=55;
    c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(c.reading);
    s.pitch=18;
    c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(c.reading);
    s.pitch=17;
    c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(!c.reading);
    s.usingItem=true;
    c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(c.reading);
    settings.mapCamera=false;
    c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(!c.reading);
    s={};
    s.riding="minecraft:oak_boat";
    c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(c.passenger.amount==0);
    s.riding="minecraft:nautilus";
    c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(c.passenger.amount>0);
    s.group="CROSSBOW";s.usingItem=true;
    c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(!c.ranged.amount);
    s.charged=true;
    c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(c.ranged.amount>0);
    for (auto g:{"SPEAR","TRIDENT","BOW","THROWABLE"}) {
        s={};s.group=g;s.usingItem=g!=std::string_view("THROWABLE");
        c={};
        c.update(p,settings,s,.05f,false,d::infinity);
        CHECK(c.ranged.amount>0);
    }
    settings.bowAndCrossbowCameraFix=false;
    c={};c.update(p,settings,s,.05f,false,d::infinity);
    CHECK(!c.ranged.amount);
    settings={};
    s={};s.gliding=true;
    d::State state;
    state.transition.active=state.transition.requested=true;
    state.transition.amount=1;
    auto miss=[](V,V)->std::optional<V> { return {}; };
    for (int i=0;i<100;++i)
        state.advance(p,s,settings,.05f,V(0),d::Axes({0,0}),70,false,V(-1),V(1),V(0),4.5f,miss,miss);
    CHECK(close(state.output.current.depth,p.elytra.lens.depth));
    CHECK(state.output.fraction==1);
    s.gliding=false;s.climbing=true;
    for (int i=0;i<100;++i)
        state.advance(p,s,settings,.05f,V(0),d::Axes({0,0}),70,false,V(-1),V(1),V(0),4.5f,miss,miss);
    CHECK(close(state.output.current.depth,p.ladder.lens.depth));
}

int main(int argc,char** argv) {
    CHECK(d::currentFrame(200,200));
    CHECK(d::currentFrame(201,200));
    CHECK(!d::currentFrame(202,200));
    CHECK(!d::currentFrame(199,200));
    rangedTiming();
    transitions();
    geometry();
    Bundle b;
    b.compat=Document::object();
    CHECK(!d::Profiles(b).aiming.speed);
    b.compat["cameras"]["aiming"]["camera"]={{"horizontal",1},{"depth",2},{"fov",80}};
    CHECK(!d::Profiles(b).aiming.speed);
    if (argc>1) {
        std::ifstream input(argv[1]);
        input>>b.compat;
        d::Profiles p(b);
        CHECK(p.passenger.speed==3.5f && p.passenger.lens.fov==68 && p.passengers.size()==2);
        CHECK(p.proximity.speed==4 && close(p.proximity.lens.x,.44f));
        CHECK(p.aiming.speed==4 && p.aiming.lens.fov==85);
        CHECK(p.map.speed==4.5f && p.map.lens.fov==55);
        CHECK(p.fence.speed==4 && p.fence.lens.depth==2.94f);
        CHECK(p.ladder.speed==4 && p.ladder.lens.y==.11f);
        CHECK(p.elytra.speed==3.5f && p.elytra.lens.depth==3.63f);
        CHECK(p.throwable.speed==4 && p.throwable.lens.fov==85);
        contexts(p);
    }
    std::cout<<count<<" Moves camera checks passed\n";
}
