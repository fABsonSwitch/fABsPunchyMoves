#pragma once
#include "MovesCamera.h"
#include "MovesSample.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <glm/glm.hpp>

namespace punchy_moves::camera::detail {
using V=glm::vec3;
constexpr float infinity=std::numeric_limits<float>::infinity();
inline float safe(float v,float low,float high,float fallback) {
    return std::isfinite(v)?std::clamp(v,low,high):fallback;
}
inline float smooth(float t,float start=0.f) {
    t=std::clamp((t-start)/(1.f-start),0.f,1.f);
    return t*t*(3.f-2.f*t);
}
inline float response(float speed,float dt) {
    return 1.f-std::exp(-std::max(.1f,speed)*std::clamp(dt,0.f,.1f));
}
// A render can land between the player tick and publication of its camera.
// Reuse the last complete lens for that tick only. View rotation stays live.
inline bool currentFrame(int now,int published) {
    return now==published || static_cast<long long>(now)-published==1;
}
struct Lens {
    float x{},y{},depth{},fov{70};
};
inline Lens base(Settings const& s) {
    return {safe(s.horizontal,-2,2,1.17f),safe(s.vertical,-1.5f,2,-.11f),
            safe(s.depth,1,8,2.5f),safe(s.fov,30,110,70)};
}
inline Lens mix(Lens a,Lens b,float t) {
    return {std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t),
            std::lerp(a.depth,b.depth,t),std::lerp(a.fov,b.fov,t)};
}
struct Profile {
    Lens lens{};
    float speed{};
};
inline Document const* child(Document const* d,std::string_view key) {
    if (!d || !d->is_object()) return nullptr;
    auto i=d->find(key);
    return i==d->end()?nullptr:&*i;
}
inline float read(Document const* d,std::string_view key,float fallback) {
    auto p=child(d,key);
    if (!p || !p->is_number()) return fallback;
    auto v=p->get<float>();
    return std::isfinite(v)?v:fallback;
}
inline Profile profile(Document const* node) {
    auto d=child(node,"camera");
    Lens l{read(d,"horizontal",infinity),read(d,"vertical",infinity),
           read(d,"depth",infinity),read(d,"fov",infinity)};
    float speed=read(d,"response",infinity);
    if (!std::isfinite(l.x) || !std::isfinite(l.y) || !std::isfinite(l.depth) ||
        !std::isfinite(l.fov) || !std::isfinite(speed)) return {};
    return {{std::clamp(l.x,-2.f,2.f),std::clamp(l.y,-1.5f,2.f),
             std::clamp(l.depth,1.f,8.f),std::clamp(l.fov,30.f,110.f)},std::max(.1f,speed)};
}
struct Profiles {
    Profile fence, proximity, ladder, elytra, passenger, map, aiming, throwable;
    std::set<std::string,std::less<>> passengers;
    float instant{1},enter{2.2f},hold{2},blendIn{5},blendOut{3.2f},mapEnter{55},mapExit{18};
    Profiles()=default;
    explicit Profiles(Bundle const& b) {
        auto defaults=child(child(&b.compat,"defaults"),"animations");
        auto cameras=child(&b.compat,"cameras");
        auto groups=child(&b.compat,"item_groups");
        auto mount=child(defaults,"passenger_state");
        auto view=child(child(child(groups,"MAP"),"animations"),"map_view");
        auto nearCamera=child(cameras,"proximity");
        fence=profile(child(defaults,"fence"));
        ladder=profile(child(defaults,"climbing"));
        elytra=profile(child(defaults,"elytra"));
        passenger=profile(mount);
        if (auto array=child(mount,"entities");array && array->is_array())
            for (auto const& value:*array) if (value.is_string()) passengers.insert(value.get<std::string>());
        map=profile(view);
        mapEnter=read(view,"look_down_enter",mapEnter);
        mapExit=read(view,"look_down_exit",mapExit);
        aiming=profile(child(cameras,"aiming"));
        throwable=profile(child(groups,"THROWABLE"));
        proximity=profile(nearCamera);
        instant=std::max(0.f,read(nearCamera,"instant_distance",instant));
        enter=std::max(instant,read(nearCamera,"enter_distance",enter));
        hold=std::max(0.f,read(nearCamera,"mining_hold_seconds",hold));
        blendIn=read(nearCamera,"blend_in_response",blendIn);
        blendOut=read(nearCamera,"blend_out_response",blendOut);
    }
};

struct Blend {
    Profile last{};
    float amount{};
    void advance(Profile p,bool enabled,float dt,float speed=0.f) {
        if (p.speed>0) last=p;
        float goal=enabled && p.speed>0?1.f:0.f;
        amount=std::lerp(amount,goal,response(speed!=0?speed:last.speed,dt));
        if (std::abs(amount-goal)<.0001f) amount=goal;
    }
    Lens apply(Lens l) const { return mix(l,last.lens,smooth(amount)); }
};
struct Context {
    Blend fence, proximity, ladder, elytra, passenger, map, ranged;
    bool onFence{},reading{};
    float miningHold{};
    Lens compose(Lens l,bool neutral=false) const {
        l=fence.apply(l);
        if (!neutral) l=proximity.apply(l);
        return ranged.apply(map.apply(passenger.apply(elytra.apply(ladder.apply(l)))));
    }
    void update(Profiles const& p,Settings const& s,Sample const& sample,float dt,bool standingOnFence,float sight,
                bool spearAttack=false) {
        if (!s.fenceCamera || !p.fence.speed) onFence=false;
        else if (standingOnFence || sample.grounded) onFence=standingOnFence;
        fence.advance(p.fence,onFence,dt);
        if (!s.proximityCamera || !p.proximity.speed) miningHold=0;
        else if (sample.mining && sight<=p.enter) miningHold=p.hold;
        else miningHold=std::max(0.f,miningHold-dt);
        bool close=s.proximityCamera && ((!sample.sprint && sight<=p.instant) || miningHold>.0001f);
        proximity.advance(p.proximity,close,dt,close?p.blendIn:p.blendOut);
        ladder.advance(p.ladder,s.ladderCamera && sample.climbing,dt);
        elytra.advance(p.elytra,s.elytraCamera && sample.gliding,dt);
        passenger.advance(p.passenger,!sample.riding.empty() && p.passengers.contains(sample.riding),dt);
        reading=s.mapCamera && sample.group=="MAP" &&
            (sample.usingItem || sample.pitch>=(reading?p.mapExit:p.mapEnter));
        map.advance(p.map,reading,dt);
        bool bow=s.bowAndCrossbowCameraFix && ((sample.group=="BOW" && sample.usingItem) ||
                 (sample.group=="CROSSBOW" && sample.charged) || sample.chargedCrossbow);
        bool thrown=s.bowAndCrossbowCameraFix && (sample.left?sample.equipment.mainGroup:sample.group)=="THROWABLE";
        bool charging=sample.usingItem && (sample.group=="SPEAR" || sample.group=="TRIDENT");
        bool spear=s.spearAndTridentCameraFix && (charging || spearAttack);
        ranged.advance(thrown && !bow && p.throwable.speed?p.throwable:p.aiming,bow || thrown || spear,dt);
    }
};

struct Angles {
    float yaw{},pitch{};
    Angles offset(float dy,float dp) const {
        return {std::remainder(yaw+dy,360.f),std::clamp(pitch+dp,-90.f,90.f)};
    }
};
struct Axes {
    V forward, right, up;
    explicit Axes(Angles a) {
        float y=glm::radians(a.yaw),x=glm::radians(a.pitch);
        right=V(-std::cos(y),0,-std::sin(y));
        forward=V(-std::sin(y)*std::cos(x),-std::sin(x),std::cos(y)*std::cos(x));
        up=glm::cross(right,forward);
    }
    V offset(Lens l) const { return right*l.x + up*l.y - forward*l.depth; }
    glm::mat3 basis() const { return {right,up,-forward}; }
};
inline V pivotShift(Axes const& native,Axes const& target,Lens l,float fraction) {
    // The native rear camera still travels four blocks back along its own look.
    return native.forward*4.f+target.offset(l)*fraction;
}
inline glm::mat4 orient(glm::mat4 const& view,Axes const& native,Axes const& target) {
    // Keep native bob, roll and translation. Only change the view basis.
    return view * glm::mat4(native.basis()*glm::transpose(target.basis()));
}
template<class Trace> float clearance(V eye,Axes const& a,Lens l,Trace&& trace) {
    auto delta=a.offset(l);
    float span=glm::length(delta);
    if (!(span>.0001f)) return 0;
    float f=1;
    for (auto d:{V(0),a.right*.12f,a.right*-.12f,a.up*.12f,a.up*-.12f}) {
        auto start=eye+d;
        if (auto hit=trace(start,start+delta))
            f=std::min(f,glm::dot(*hit-start,delta)/(span*span));
    }
    return f>=1.f?1.f:std::max(0.f,f-std::min(.08f,.08f/span));
}
// CameraMixin first clips the neutral camera against colliders. Its
// reticle then sees outlines, including blocks with no collision shape.
// The reach check starts at the actual eye, not the swimming camera pivot.
template<class Outline>
float proximitySight(V from,V forward,V eye,float reach,V low,V high,Outline&& outline) {
    if (!(reach>0.f && reach<=64.f)) return infinity;
    float span=glm::length(from-eye)+reach+1.f;
    if (!std::isfinite(span)) return infinity;
    if (auto hit=outline(from,from+forward*span)) {
        auto to=*hit-eye;
        if (glm::dot(to,to)<=reach*reach)
            return glm::length(*hit-glm::clamp(*hit,low,high));
    }
    return infinity;
}
inline float recover(float previous,float allowed,float dt) {
    if (!std::isfinite(allowed)) return 0;
    allowed=std::clamp(allowed,0.f,1.f);
    if (allowed<=previous) return allowed;
    float v=std::lerp(previous,allowed,response(7,dt));
    return allowed-v<.0001f?allowed:v;
}
struct Transition {
    bool active{}, requested{}, manual{}, spyglass{};
    float amount{};
    Lens target{};
    void overrideView() { *this={};manual=true; }
    bool moving() const { return active && (amount<1.f || !requested); }
    Lens lens(float vanillaFov) const {
        return {target.x*smooth(amount,.18f),target.y*smooth(amount,.12f),
                target.depth*smooth(amount),std::lerp(vanillaFov,target.fov,smooth(amount,.30f))};
    }
    // Return the native perspective to request. Never switch merely because a
    // saved preference was true when a first-person world opened.
    int update(int view,bool changed,bool enabled,std::optional<bool> command,bool scope,
               Lens configured,Lens contextual,float dt) {
        if (command) {
            manual=false;spyglass=false;
            if (*command) { active=requested=true;view=1;target=configured; }
            else if (active) { requested=false;target=contextual; }
            else { view=0;manual=true; }
        } else if (changed || (active && view!=1)) {
            overrideView();
        }
        if (!manual && view==1 && !active && !spyglass && enabled) {
            active=requested=true;target=configured;
        }
        if (active && requested && !enabled && !command) { requested=false;target=contextual; }
        if (active && requested && scope) { spyglass=true;requested=false;target=contextual; }
        if (spyglass && !scope) {
            spyglass=false;
            if (enabled) { active=requested=true;view=1;target=configured; }
        }
        if (active) {
            amount=std::clamp(amount+std::clamp(dt,0.f,.1f)/(requested?.9f:-.72f),0.f,1.f);
            if (amount<.000001f) amount=0;
            if (amount>.999999f) amount=1;
            if (!requested && amount<=0) { active=false;view=0; }
        }
        return view;
    }
};

struct Output {
    Lens previous{},current{};
    float before{1},fraction{1};
    bool moving{};
    Lens at(float alpha) const { return mix(previous,current,alpha); }
    float travel(float alpha) const { return std::lerp(before,fraction,alpha); }
    bool hide(float alpha,float width) const {
        auto l=at(alpha);
        auto f=travel(alpha);
        float w=std::max(width,.001f);
        float distance=glm::length(V(l.x,l.y,l.depth))*f;
        // AvatarCameraVisibility fades the centered avatar between .75 and
        // 2.5 body widths. This pass has a binary mask, so keep the center
        // clear through the first half of that interval during a transition.
        bool centered=std::max(std::abs(l.x),std::abs(l.y))*f<w*.5f;
        return (moving && (l.depth<.58f || (centered && distance<w*(.75f+2.5f)*.5f))) ||
            ((moving || f<1.f) && distance<w*.75f);
    }
};
struct State {
    std::uint64_t actor{};
    std::uintptr_t token{};
    int dimension{}, tick{}, lastView{-1};
    bool ready{}, initialized{};
    std::optional<bool> command;
    Transition transition;
    Context context{};
    Output output{};
    Angles look{};
    std::optional<Angles> orbit, release;
    using Clock=std::chrono::steady_clock;
    std::optional<Clock::time_point> spearUntil;

    void stopOrbit(bool align) {
        if (align && orbit) release=orbit;
        else if (!align) release.reset();
        orbit.reset();
    }
    void manual() {
        stopOrbit(true);transition.overrideView();context={};command.reset();initialized=false;
    }
    void suspend() { ready=false;stopOrbit(false);initialized=false; }
    std::optional<bool> toggle() {
        if (!ready) return {};
        command=!command.value_or(transition.requested);
        return command;
    }
    bool toggleOrbit(bool supported) {
        if (orbit) { stopOrbit(true);return true; }
        if (!supported || !ready || !transition.active || !transition.requested || command==false) return false;
        orbit=look;release.reset();return true;
    }
    bool turn(float yaw,float pitch) {
        if (!ready || !orbit || !std::isfinite(yaw) || !std::isfinite(pitch)) return false;
        orbit=orbit->offset(yaw,pitch);return true;
    }
    void bind(Sample const& s,std::uintptr_t owner) {
        if (actor!=s.actor || token!=owner || dimension!=s.dimension || tick>s.tick) {
            *this={};actor=s.actor;token=owner;dimension=s.dimension;
        }
    }
    int perspective(Sample const& sample,Settings const& settings,int view,float dt) {
        ready=true;
        tick=sample.tick;
        // The primary attack window follows the local player across item
        // swaps and camera transitions. It also runs while the game pauses.
        if (sample.spearStart) spearUntil=*sample.spearStart+std::chrono::seconds(4);
        bool scope=sample.usingItem && (sample.group=="SPYGLASS" || sample.item=="minecraft:spyglass");
        auto config=base(settings);
        lastView=transition.update(view,lastView>=0 && view!=lastView,settings.enabled,
                                  command,scope,config,context.compose(config),dt);
        command.reset();
        if (!transition.requested) stopOrbit(true);
        if (!transition.active) { context={};initialized=false; }
        return lastView;
    }
    template<class Trace,class Outline>
    void advance(Profiles const& p,Sample const& sample,Settings const& settings,float dt,
                 V eye,Axes const& axes,float fov,bool fence,V low,V high,
                 V physicalEye,float reach,Trace&& trace,Outline&& outline,
                 Clock::time_point now=Clock::now()) {
        Lens goal=transition.lens(fov);
        bool moving=transition.moving();
        if (!moving) {
            float sight=infinity;
            auto config=base(settings);
            if (settings.proximityCamera && p.proximity.speed) {
                // Exclude the proximity blend from the sight ray to avoid
                // the camera retriggering itself as it changes position.
                auto neutral=context.compose(config,true);
                auto d=axes.offset(neutral)*clearance(eye,axes,neutral,trace);
                sight=proximitySight(eye+d,axes.forward,physicalEye,reach,low,high,outline);
            }
            context.update(p,settings,sample,dt,fence,sight,spearUntil && now<*spearUntil);
            goal=context.compose(config);
        }
        // Each context already follows the response specified in the pack.
        // Filtering its result again delays the shoulder behind the zoom.
        auto current=goal;
        float fraction=recover(initialized?output.fraction:1.f,clearance(eye,axes,current,trace),dt);
        output={initialized?output.current:current,current,
                initialized?std::min(output.fraction,fraction):fraction,fraction,moving};
        initialized=true;
    }
};
} // namespace punchy_moves::camera::detail
