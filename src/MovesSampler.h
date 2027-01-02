#pragma once

#include "MovesRotation.h"
#include <algorithm>
#include <bitset>
#include <limits>
#include <utility>

namespace punchy_moves {
enum class Bone : unsigned { Root, Waist, Body, Head, RightArm, LeftArm, RightLeg, LeftLeg, RightItem, LeftItem };
enum class Component : unsigned { Position, Rotation, Scale };
inline constexpr std::array<std::string_view, 10> boneNames{
    "root", "waist", "body", "head", "right_arm", "left_arm",
    "right_leg", "left_leg", "right_item", "left_item"
};
inline constexpr size_t bones = boneNames.size(), slots = 3 * bones;
using Mask = std::bitset<bones>;
inline constexpr size_t slot(Bone bone, Component part) {
    return 3 * size_t(bone) + size_t(part);
}
inline Bone boneId(std::string_view name) {
    auto i = std::find(boneNames.begin(), boneNames.end(), name);
    detail::require(i != boneNames.end());
    return Bone(i - boneNames.begin());
}
inline Component component(std::string_view name) {
    if (name == "rotation") return Component::Rotation;
    if (name == "position") return Component::Position;
    detail::require(name == "scale");
    return Component::Scale;
}
inline constexpr Vector neutral(size_t i) {
    return i % 3 == 2 ? Vector{1, 1, 1} : Vector{};
}
inline double smoother(double x) {
    x = std::clamp(x, 0., 1.);
    return x*x*x*(10.+x*(6.*x-15.));
}

// Preserve the raw layer clocks through partial-tick sampling. Java applies
// its smoother step after interpolation and adds the look angles per axis.
struct HeadAim {
    double look{1.}, scope{}, wings{};
    void tick(bool consuming,bool lookingThroughGlass,double rotation) {
        look=std::clamp(look+(consuming?-.3333333:.125),0.,1.);
        scope=std::clamp(scope+(lookingThroughGlass?.4:-.3),0.,1.);
        wings=rotation;
    }
    Vector apply(Vector head,double pitch,double yaw) const {
        double weight=smoother(look)*(1.-smoother(scope));
        head[0]+=std::clamp(std::remainder(pitch,360.),-80.,80.)*weight*(1.-smoother(wings));
        head[1]+=std::clamp(std::remainder(yaw,360.),-85.,85.)*weight;
        return head;
    }
};
struct Pose {
    std::array<Vector, slots> value{};
    std::bitset<slots> authored{};
    HeadAim aim;
    double cartGrip{},crawlContact{};
    Pose() {
        for (size_t i = 2; i < slots; i += 3) value[i] = {1, 1, 1};
    }
    Vector const& get(Bone b, Component c) const { return value[slot(b, c)]; }
    void set(size_t i, Vector const& v) { value.at(i) = v; authored.set(i); }
};

inline double length(Clip const& clip) {
    if (clip.duration && *clip.duration > 0) return std::max(1e-4, *clip.duration);
    double end = 1e-4;
    for (auto const& t : clip.tracks)
        if (!t.keys.empty()) end = std::max(end, t.keys.back().seconds);
    return end;
}
inline double localTime(Clip const& clip, double elapsed, bool holdLast = false, bool reverse = false) {
    double const end = length(clip);
    if (holdLast) return end;
    double t = std::isfinite(elapsed) ? std::max(0., elapsed) : 0.;
    t = clip.loop == Loop::Repeat ? std::fmod(t, end) : std::min(t, end);
    return reverse ? end - t : t;
}
inline Vector sample(Track const& track, double seconds, double loopEnd = 0) {
    auto const& keys = track.keys;
    if (keys.empty() || !std::isfinite(seconds)) return neutral(size_t(component(track.channel)));
    if (seconds < keys.front().seconds) return keys.front().pre;
    if (seconds >= keys.back().seconds) return keys.back().post;
    auto hi = std::upper_bound(keys.begin(), keys.end(), seconds,
        [](double t, Key const& k) { return t < k.seconds; });
    auto lo = hi - 1;
    if (seconds == lo->seconds) return lo->post;
    double u = (seconds - lo->seconds) / (hi->seconds - lo->seconds);
    Vector result{};
    if (lo->curve == Curve::CatmullRom || hi->curve == Curve::CatmullRom) {
        auto before = lo == keys.begin() ? lo : lo - 1;
        auto after = hi + 1 == keys.end() ? hi : hi + 1;
        if (loopEnd > 0 && lo == keys.begin()) {
            auto boundary = std::lower_bound(keys.begin(), keys.end(), loopEnd,
                [](Key const& k, double t) { return k.seconds < t; });
            if (boundary != keys.begin()) before = boundary - 1;
        }
        if (loopEnd > 0 && hi+1 == keys.end() && keys.size() > 2) after = keys.begin()+1;
        auto const& p0 = before->post;
        auto const& p3 = after->pre;
        for (size_t i = 0; i != 3; ++i) {
            auto a = lo->post[i], b = hi->pre[i];
            auto tangentA = .5 * (b - p0[i]), tangentB = .5 * (p3[i] - a);
            result[i] = a + u * (tangentA + u * (3 * (b-a) - 2*tangentA - tangentB
                        + u * (2 * (a-b) + tangentA + tangentB)));
        }
    } else {
        if (hi->curve == Curve::InOutSine) u = .5 - .5 * std::cos(3.141592653589793 * u);
        else if (hi->curve == Curve::OutBack) {
            double x = u-1.;
            u = 1 + x*x*(1.70158 + 2.70158*x);
        }
        for (size_t i = 0; i != 3; ++i) result[i] = std::lerp(lo->post[i], hi->pre[i], u);
    }
    return result;
}
inline Pose sample(Clip const& clip, double elapsed, bool holdLast = false, bool reverse = false, bool once = false) {
    double t = localTime(clip, elapsed, holdLast, reverse);
    if (once && !holdLast) {
        t = std::clamp(std::isfinite(elapsed) ? elapsed : 0., 0., length(clip));
        if (reverse) t = length(clip)-t;
    }
    double loopEnd = !once && clip.loop == Loop::Repeat ? length(clip) : 0.;
    Pose p;
    for (auto const& track : clip.tracks)
        p.set(slot(boneId(track.bone), component(track.channel)), sample(track, t, loopEnd));
    return p;
}
// Map authored waist motion to the standard torso, head and arm joints.
// The virtual waist remains available in raw samples only.
inline void modelSpace(Pose& p, bool idle) {
    if (idle) {
        auto i=slot(Bone::Root,Component::Position);
        auto delta=rotation::transform(rotation::quat(p.value[i+1]),{0.,12.*p.value[i+2][1],0.});
        auto pos=p.value[i];
        pos[0]-=delta[0]; pos[1]+=delta[1]-12.; pos[2]-=delta[2];
        if (pos != p.value[i]) p.set(i,pos);
    }
    auto w=slot(Bone::Waist,Component::Position);
    if (!(p.authored[w] || p.authored[w+1] || p.authored[w+2])) return;
    auto turn = rotation::quat(p.value[w+1]);
    for (auto b : {Bone::Body,Bone::Head,Bone::RightArm,Bone::LeftArm}) {
        Vector pivot{};
        if (b==Bone::RightArm || b==Bone::LeftArm) pivot={b==Bone::RightArm?-5.:5.,2.,0.};
        auto i=slot(b,Component::Position);
        auto pos = p.value[i], scale = p.value[i+2];
        pos[1]=-pos[1];
        for (size_t j=0;j<3;++j) {
            pos[j]=(pos[j]+pivot[j])*p.value[w+2][j];
            scale[j]*=p.value[w+2][j];
        }
        pos=rotation::transform(turn,pos);
        pos[1]=-pos[1];
        pivot[1]=-pivot[1];
        for (size_t j=0;j<3;++j) pos[j]+=p.value[w][j]-pivot[j];
        p.set(i,pos);
        p.set(i+1,rotation::angles(rotation::multiply(turn,rotation::quat(p.value[i+1]))));
        p.set(i+2,scale);
    }
    for (size_t j=0;j<3;++j) { p.value[w+j]=neutral(w+j); p.authored.reset(w+j); }
}
inline Pose mix(Pose const& a, Pose const& b, double weight) {
    if (!(weight > 0)) return a;
    if (weight >= 1) return b;
    Pose p;
    p.authored = a.authored | b.authored;
    p.crawlContact=std::lerp(a.crawlContact,b.crawlContact,weight);
    p.aim={std::lerp(a.aim.look,b.aim.look,weight),std::lerp(a.aim.scope,b.aim.scope,weight),
           std::lerp(a.aim.wings,b.aim.wings,weight)};
    for (size_t i = 0; i < slots; ++i)
        if (p.authored[i]) {
            if (i%3==1) p.value[i] = rotation::mix(a.value[i],b.value[i],weight);
            else for (size_t j = 0; j < 3; ++j)
                p.value[i][j] = std::lerp(a.value[i][j], b.value[i][j], weight);
        }
    return p;
}

// Dispatch only within a requested time window, never interpret payloads.
// A negative previous time includes cues at zero. Seek explicitly on overflow.
template<class Visitor>
bool visitEvents(Clip const& clip, double previous, double now, Visitor&& send) {
    if (!std::isfinite(previous) || !std::isfinite(now) || now < 0 || now < previous) return false;
    if (clip.events.empty()) return true;
    double end = length(clip);
    double first = 0, last = 0;
    if (clip.loop == Loop::Repeat) {
        first = std::floor(std::max(0., previous) / end);
        last = std::floor(now / end);
        if (last > 1.e12 || last - first > 32) return false;
    }
    for (double i = first; i <= last; ++i) for (auto const& e : clip.events) {
        auto t = i * end + e.seconds;
        if (e.seconds <= end && previous < t && t <= now) send(e);
    }
    return true;
}
} // namespace punchy_moves
