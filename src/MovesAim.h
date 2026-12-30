#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <glm/glm.hpp>

namespace punchy_moves::camera::aim {
using Point=glm::vec3;
struct Ray {
    Point origin,forward;
};
struct Reach {
    float block,entity;
};
// The client can report the broad search limit (1000 in Creative)
// here. Restrict both searches to what the player can actually reach.
inline Reach reach(float block,float entity,float nativeRange) {
    if (!(nativeRange>0) || !std::isfinite(nativeRange)) return {};
    return {std::min(block,nativeRange),std::min(entity,nativeRange)};
}
inline float square(Point v) { return glm::dot(v,v); }
inline bool finite(Point v) { return std::isfinite(square(v)); }

// CenterAimRay in Moves 1.1d uses a point at depth .5 and the pinhole at
// homogeneous (0,0,1,0). Keep projection offsets, bob, roll and hurt rotation.
inline std::optional<Ray> unproject(glm::mat4 const& view,glm::mat4 const& projection) {
    auto inverse=glm::inverse(projection*view);
    auto a=inverse[2], b=inverse[3]+a*.5f;
    if (!(std::abs(a.w)>=1.e-7f && std::abs(b.w)>=1.e-7f) ||
        !std::isfinite(a.w) || !std::isfinite(b.w)) return {};
    auto origin=Point(a)/a.w;
    auto d=Point(b)/b.w-origin;
    float n=square(d);
    if (!finite(origin) || !std::isfinite(n) || n<1.e-12f) return {};
    return Ray{origin,d/std::sqrt(n)};
}

// Bedrock's view can be relative to the world renderer's camera position.
// Reject a stale position, a UI projection or a foreign orientation. The
// fallback is the same clipped offset and axes that drove the camera.
inline Ray rendered(Ray target,Point renderer,std::optional<Ray> const& matrix) {
    if (square(renderer-target.origin)<=.25f) target.origin=renderer;
    if (!matrix || !(glm::dot(matrix->forward,target.forward)>.5f)) return target;
    if (square(matrix->origin)<=.25f) target.origin+=matrix->origin;
    else if (square(matrix->origin-target.origin)<=.25f) target.origin=matrix->origin;
    target.forward=matrix->forward;
    return target;
}
inline bool current(int renderedTick,int tick,Point oldEye,Point eye) {
    auto elapsed=static_cast<long long>(tick)-renderedTick;
    return elapsed>=0 && elapsed<=1 && square(oldEye-eye)<=4.f;
}
struct Snapshot {
    Ray ray;
    Point eye;
    int tick;
};
// CameraTargeting uses the current shoulder position and forward vector
// until a center projection is available for this viewer.
template<class Project>
Ray forPick(std::optional<Snapshot> const& snap,int tick,Point eye,Project&& project) {
    if (snap && current(snap->tick,tick,snap->eye,eye)) return snap->ray;
    return project();
}
inline bool eligible(bool cursor,bool sameLocalView,bool playing,bool touch,
                     bool indirect,bool liquid,bool physicsWater) {
    return !cursor && sameLocalView && playing && !touch && !indirect && !liquid && !physicsWater;
}

// The longer scan compensates for the shoulder setback only. Both hits are
// independently checked from the player's eye against their native ranges.
struct Scan {
    Point eye,from,to;
    Reach reach;
    float distance2;
};
inline std::optional<Scan> scan(Ray ray,Point eye,Reach reach) {
    if (!(reach.block>0 && reach.entity>0 && reach.block<=64 && reach.entity<=64) ||
        !(square(eye-ray.origin)<=100.f) || !(std::abs(square(ray.forward)-1.f)<.001f)) return {};
    float span=std::max(reach.block,reach.entity)+glm::length(ray.origin-eye)+1.f;
    return Scan{eye,ray.origin,ray.origin+span*ray.forward,reach,span*span};
}
enum class Choice { Miss, Block, Entity };

// The first outline stops entity discovery even when the block itself
// cannot be reached from the eye. An entity tied with a block loses.
template<class SameBlock,class Collider>
Choice choose(Scan const& s,std::optional<Point> block,std::optional<Point> entity,
              SameBlock&& sameBlock,Collider&& collider) {
    auto limit=block?std::min(square(*block-s.from),s.distance2):s.distance2;
    if (entity && square(*entity-s.from)<limit) {
        auto d2=square(*entity-s.eye);
        if (d2<=s.reach.entity*s.reach.entity) {
            std::optional<Point> wall=collider(s.eye,*entity);
            if (!wall || square(*wall-s.eye)+1.e-4f>=d2) return Choice::Entity;
        }
    }
    if (block && square(*block-s.from)<=s.distance2) {
        auto d=*block-s.eye;
        auto d2=square(d);
        if (d2<=s.reach.block*s.reach.block &&
            sameBlock(s.eye,*block+(d2>1.e-12f?.01f/std::sqrt(d2):0.f)*d))
            return Choice::Block;
    }
    return Choice::Miss;
}
} // namespace punchy_moves::camera::aim
