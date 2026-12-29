#pragma once
#include "MovesRig.h"
#include <array>
#include <optional>

class LocalPlayer;
namespace punchy_moves::climb {
inline float wrap(float v) {
    auto r=std::fmod(v,360.f);
    return r>=180.f?r-360.f:r< -180.f?r+360.f:r;
}
inline float interpolate(float a,float b,float t) { return a+wrap(b-a)*t; }
// Bedrock ladder facing points out of the block. Render toward its support.
inline std::optional<float> ladder(int direction) {
    switch (direction) {
    case 2: return 0.f;
    case 3: return 180.f;
    case 4: return -90.f;
    case 5: return 90.f;
    default: return {};
    }
}
enum Side : unsigned { North,East,South,West };
using Supports=std::array<bool,4>;
// Horizontal order, nearest-face test and 0.075 block hysteresis from
// ClimbFacing. A freestanding climbable retains its last known heading.
inline float nearest(Supports sides,double x,double z,float prior) {
    x=std::clamp(x,0.,1.);
    z=std::clamp(z,0.,1.);
    std::array<double,4> d{z,1.-x,1.-z,x};
    constexpr std::array<float,4> yaw{180,-90,0,90};
    int best=-1;
    for (int i=0;i<4;++i) if (sides[i] && (best<0 || d[i]<d[best])) best=i;
    if (best<0) return prior;
    for (int i=0;i<4;++i)
        if (sides[i] && std::abs(wrap(yaw[i]-prior))<.01f && d[i]<=d[best]+.075) return yaw[i];
    return yaw[best];
}
struct State {
    float previous{},weight{},previousTarget{},target{},bodyBefore{},bodyNow{};
    bool attached{};
    bool active() const { return attached || weight>0.f; }
    // AvatarRenderStateTracker updates the lock once per tick. Interpolate
    // both the shortest yaw arc and the scalar ramp at render time.
    void advance(int ticks,float before,float now,float view,std::optional<float> face) {
        if (!std::isfinite(before) || !std::isfinite(now) || !std::isfinite(view) ||
            (face && !std::isfinite(*face))) { *this={};return; }
        if (ticks<=0) return;
        previous=weight;
        previousTarget=target;
        bodyBefore=before;
        bodyNow=now;
        target=face.value_or(view);
        if (!active()) previousTarget=target;
        attached=face.has_value();
        auto step=.2f*float(std::min(ticks,5));
        weight=std::clamp(previous+(attached?step:-step),0.f,1.f);
    }
    float offset(float alpha) const {
        if (!(alpha>=0.f && alpha<=1.f)) return 0;
        auto x=std::lerp(previous,weight,alpha);
        auto blend=x*x*x*(x*(x*6.f-15.f)+10.f);
        if (!(blend>1.e-4f)) return 0;
        float goal=attached?interpolate(previousTarget,target,alpha):target;
        return blend*wrap(goal-interpolate(bodyBefore,bodyNow,alpha));
    }
};

State sample(::LocalPlayer&,State previous,int elapsed,bool climbing);

// Apply only to prepared render channels. The inverse turn is expressed in
// head-parent space, including the authored root, waist and torso rotations.
// Never turn the player, move an input ray or change an arm-local socket.
inline void apply(body::rig::Result& pose,std::span<body::rig::Node const> nodes,float degrees) {
    namespace r=body::rig;
    if (!std::isfinite(degrees) || std::abs(degrees)<1.e-5f || pose.layout.kind==r::Kind::None) return;
    auto resolved=[&](r::Part p) {
        return r::read(pose.write[p]?pose.target[p]:nodes[pose.layout.index[p]].live);
    };
    auto root=resolved(r::Root);
    auto head=resolved(r::Head);
    auto parent=r::chain(r::chain(root,resolved(r::Waist)),resolved(r::Body)).rot;
    auto turn=rotation::quat({0,degrees,0});
    auto undo=rotation::multiply(rotation::inverse(parent),rotation::multiply(rotation::inverse(turn),parent));
    head.rot=rotation::multiply(undo,head.rot);
    root.rot=rotation::multiply(turn,root.rot);
    root.pos=rotation::transform(turn,root.pos);
    pose.target[r::Root]=r::encode(root);
    pose.target[r::Head]=r::encode(head);
    pose.write.set(r::Root);
    pose.write.set(r::Head);
}
} // namespace punchy_moves::climb
