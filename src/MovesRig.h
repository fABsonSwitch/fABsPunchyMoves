#pragma once
#include "MovesBody.h"
#include <span>
#include <string_view>

namespace punchy_moves::body::rig {
using Raw = std::array<float,9>;
struct Node {
    std::string_view name;
    int parent{}, hierarchy{-1};
    Raw rest{}, live{};
};
enum class Kind { None, Stock, Epic };
enum Part : std::size_t {
    Root, Waist, Body, Head, RightArm, LeftArm, RightLeg, LeftLeg, RightItem, LeftItem,
    RightForearm, LeftForearm, RightShin, LeftShin, Count
};
constexpr std::array<std::string_view,Count> names{
    "root","waist","body","head","rightarm","leftarm","rightleg","leftleg",
    "rightitem","leftitem","rightforearm","leftforearm","rightshin","leftshin"
};
static_assert(size_t(Bone::LeftItem)==LeftItem && bones==RightForearm);
struct Layout {
    Kind kind{};
    std::array<int,Count> index{};
    bool narrow{};
};
struct Result {
    Layout layout;
    std::array<Raw,Count> target{};
    std::bitset<Count> write{};
};
inline bool same(std::string_view a, std::string_view b) {
    if (a.size()!=b.size()) return false;
    for (size_t i=0;i<a.size();++i) {
        char c=a[i];
        if (c>='A' && c<='Z') c=char(c+'a'-'A');
        if (c!=b[i]) return false;
    }
    return true;
}
// Physics Pro can hide a replaced leg before controller evaluation by
// shrinking its rest and live scales. Normalize only our private copy of
// the rest scale. The original masked scale belongs to the cloth renderer.
inline constexpr float legMask=1.f/4096.f;
inline bool hiddenLegScale(Raw const& v) {
    return std::abs(v[6])<=32.f*legMask && std::abs(v[7])<=32.f*legMask &&
           std::abs(v[8])<=32.f*legMask;
}
inline void normalizeLegRest(Node& n) {
    if (n.rest[6]!=legMask || n.rest[7]!=legMask || n.rest[8]!=legMask ||
        !hiddenLegScale(n.live) || !(same(n.name,names[LeftLeg]) || same(n.name,names[RightLeg]))) return;
    n.rest[6]=n.rest[7]=n.rest[8]=1.f;
}
inline void preserveMasks(Part part,Raw const& live,Raw& target) {
    // A late cloth draw uses 1/16384 of the live scale and requires its
    // exact original bits when restoring the limb after its draw.
    bool leg=(part==LeftLeg || part==RightLeg || part==LeftShin || part==RightShin) && hiddenLegScale(live);
    for (size_t i=6;i<9;++i) if (leg || std::abs(live[i])<1.e-5f) target[i]=live[i];
}

inline int parent(Part part,Kind kind) {
    switch (part) {
    case Root: return -1;
    case Waist: case RightLeg: case LeftLeg: return Root;
    case Body: return Waist;
    case Head: case RightArm: case LeftArm: return Body;
    case RightItem: return int(kind==Kind::Epic ? RightForearm : RightArm);
    case LeftItem: return int(kind==Kind::Epic ? LeftForearm : LeftArm);
    case RightForearm: return RightArm;
    case LeftForearm: return LeftArm;
    case RightShin: return RightLeg;
    case LeftShin: return LeftLeg;
    default: return -1;
    }
}
inline Vector offset(Part part,Kind kind,bool narrow,size_t count) {
    double side=(part==RightArm || part==RightItem || part==RightLeg) ? -1. : 1.;
    bool epic=kind==Kind::Epic;
    switch (part) {
    case Root: return {0.,-24.,0.};
    case Waist: return epic ? Vector{0.,13.02355,-.01514} : Vector{0.,12.,0.};
    case Body: return epic ? Vector{0.,10.97645,.01514} : Vector{0.,12.,0.};
    case Head: return {};
    case RightArm: case LeftArm:
        return epic ? Vector{6.*side,-1.70317,-.01514} : Vector{5.*side,narrow?-2.5:-2.,0.};
    case RightLeg: case LeftLeg:
        return epic ? Vector{side*1.9,12.17826,-.01533} : Vector{side*1.9,12.,0.};
    case RightItem: case LeftItem:
        return epic ? Vector{0.,-4.33925,.48} : Vector{side,-7.,count==17?1.:0.};
    case RightForearm: case LeftForearm: return {0.,-4.8,0.};
    case RightShin: case LeftShin: return {0.,-5.99552,0.};
    default: return {};
    }
}
inline Layout identify(std::span<Node const> input,int hierarchy) {
    auto count=input.size();
    Kind kind = count==75 ? Kind::Epic :
                (count==17 || count==22 || count==26) ? Kind::Stock : Kind::None;
    if (kind==Kind::None || hierarchy<0) return {};
    Layout layout;
    layout.kind=kind;
    layout.index.fill(-1);
    for (size_t i=0;i<count;++i) {
        auto const& node=input[i];
        for (size_t j=0;j<Count;++j) if (same(node.name,names[j])) {
            if (layout.index[j]>=0 || (kind==Kind::Stock && j>=RightForearm)) return {};
            layout.index[j]=static_cast<int>(i);
            if (j==RightArm && kind==Kind::Stock && std::abs(node.rest[1]+2.5f)<.002f) layout.narrow=true;
            break;
        }
    }
    size_t n=kind==Kind::Epic ? Count : size_t(RightForearm);
    for (size_t i=0;i<n;++i) {
        int idx=layout.index[i];
        if (idx<0) return {};
        auto const& node=input[size_t(idx)];
        auto p=parent(Part(i),kind);
        int expected=p<0?-1:layout.index[size_t(p)];
        // -2 indicates the parent is still unresolved. Accept only a known
        // hierarchy with its complete rest signature in that case.
        if (node.parent!=-2 && node.parent!=expected) return {};
        if (node.hierarchy!=-1 && node.hierarchy!=hierarchy) return {};
        auto anchor=offset(Part(i),kind,layout.narrow,count);
        for (size_t j=0;j<9;++j) {
            double value=j<3 ? anchor[j] : j<6 ? 0. : 1.;
            if (!std::isfinite(node.rest[j]) || !std::isfinite(node.live[j]) ||
                std::abs(value-node.rest[j])>.002) return {};
        }
    }
    return layout;
}

struct Transform {
    Vector pos{};
    rotation::Q rot{};
    Vector scale{1.,1.,1.};
};
inline Transform read(Raw const& v) {
    return {{v[0],-v[1],v[2]},rotation::quat({v[3],v[4],v[5]}),{v[6],v[7],v[8]}};
}
inline Raw encode(Transform const& value) {
    auto r=rotation::angles(value.rot);
    return {float(value.pos[0]),float(-value.pos[1]),float(value.pos[2]),float(r[0]),float(r[1]),float(r[2]),
            float(value.scale[0]),float(value.scale[1]),float(value.scale[2])};
}
inline Transform chain(Transform const& parentPose,Transform local) {
    for (size_t i=0;i<3;++i) {
        local.pos[i]*=parentPose.scale[i];
        local.scale[i]*=parentPose.scale[i];
    }
    local.pos=rotation::transform(parentPose.rot,local.pos);
    for (size_t i=0;i<3;++i) local.pos[i]+=parentPose.pos[i];
    local.rot=rotation::multiply(parentPose.rot,local.rot);
    return local;
}
inline bool relative(Transform const& parentPose, Transform& world) {
    auto inverse=rotation::inverse(parentPose.rot);
    for (size_t i=0;i<3;++i) world.pos[i]-=parentPose.pos[i];
    world.pos=rotation::transform(inverse,world.pos);
    world.rot=rotation::multiply(inverse,world.rot);
    for (size_t i=0;i<3;++i) {
        if (std::abs(parentPose.scale[i])<1.e-7) return false;
        world.pos[i]/=parentPose.scale[i];
        world.scale[i]/=parentPose.scale[i];
    }
    return true;
}
// Bedrock can report every parent as unresolved (-2) when a player rig is
// first evaluated. Accept the cape then only by its stock pivot behind the
// neck. Scale is left out because a cloth mask may already have reduced it.
inline bool capeOnBody(Node const& node,Layout const& layout,int hierarchy) {
    if (!same(node.name,"cape") || layout.index[Body]<0) return false;
    if (node.parent==layout.index[Body]) return true;
    if (node.parent!=-2 || (node.hierarchy!=-1 && node.hierarchy!=hierarchy)) return false;
    constexpr std::array<float,6> pivot{0,0,3,0,0,0};
    for (size_t i=0;i<pivot.size();++i) if (!(std::abs(node.rest[i]-pivot[i])<=.002f)) return false;
    return true;
}
// A cape mounted on the animated body inherits its displacement from that
// bone. Keep the native flap angles and any zero-scale cloth mask intact.
inline Raw pinCape(Raw live, Raw const& rest) {
    for (int axis=0;axis<3;++axis) live[axis]=rest[axis];
    return live;
}
inline bool has(Pose const& p,Part part) {
    auto k=size_t(part)*3;
    return p.authored[k] || p.authored[k+1] || p.authored[k+2];
}
inline Transform delta(Pose const& p,Part part) {
    size_t i=3*size_t(part);
    Transform out;
    if (p.authored[i]) { out.pos=p.value[i];out.pos[1]*=-1.; }
    if (p.authored[i+1]) out.rot=rotation::quat(p.value[i+1]);
    if (p.authored[i+2]) out.scale=p.value[i+2];
    return out;
}

// The stock table is already local to each Bedrock parent. It must
// bypass sibling correction, head aim and Java waist reconstruction.
inline Result solveRecorded(std::span<Node const> input,int hierarchy,Recorded const& body,unsigned sockets) {
    auto layout=identify(input,hierarchy);
    if (layout.kind!=Kind::Stock || !body.valid()) return {};
    Result result;
    result.layout=layout;
    for (size_t i=0;i<bones;++i) {
        if (!body.has(i) || (i==RightItem && (sockets&1)) || (i==LeftItem && (sockets&2))) continue;
        auto& node=input[size_t(layout.index[i])];
        Raw target=node.rest;
        for (size_t j=0;j<9;++j) {
            float offset=body.data[9*i+j];
            if (j<6) target[j]+=offset;
            else target[j]*=offset;
            if (!std::isfinite(target[j]) || std::abs(target[j])>65536.f) return {};
        }
        preserveMasks(Part(i),node.live,target);
        result.write.set(i);
        result.target[i]=target;
    }
    return result;
}


// Dry crawls use a rotated root and the original Java neck height. Keep
// both shoulders there. Rotate only the arm that would cross the floor,
// taking the wrist and any held item with it. Model Y increases downwards.
inline void supportPalm(Transform const& neck,Transform& arm,Kind kind,bool left,double blend) {
    auto world=chain(neck,arm);
    auto axis=rotation::transform(world.rot,{0.,1.,0.});
    double horizontal=std::hypot(axis[0],axis[2]);
    if (horizontal<1.e-5) return;
    double fx=axis[0]/horizontal, fz=axis[2]/horizontal;
    // The stock palm sits one pixel outboard. The hinged rig centres
    // its forearm at 4.8 px, followed by 5.49683 px to the fingertip.
    bool hinged=kind==Kind::Epic;
    double pad=hinged?.30:.10;
    double centre=hinged?0.:(left?1.:-1.);
    double top=(hinged?4.8:5.)-pad, bottom=(hinged?10.29683:10.)+pad;
    double limit=24.-world.pos[1]-.025;
    double angle=0.;
    for (double y : {top,bottom}) for (double x : {centre-2.-pad,centre+2.+pad}) for (double z : {-2.-pad,2.+pad}) {
        auto v=rotation::transform(world.rot,{x*world.scale[0],y*world.scale[1],z*world.scale[2]});
        if (v[1]<=limit) continue;
        double reach=fx*v[0]+fz*v[2];
        if (reach<=0.) continue;
        double tilt=std::atan2(v[1],reach)-std::asin(std::clamp(limit/std::hypot(v[1],reach),-1.,1.));
        angle=std::max(angle,tilt);
    }
    if (angle<=0.) return;
    // Bound nonstandard packs and fade through interpolated pose changes.
    double half=.5*std::min(angle,std::numbers::pi/4.)*blend;
    rotation::Q lift{std::cos(half),fz*std::sin(half),0.,-fx*std::sin(half)};
    arm.rot=rotation::multiply(rotation::inverse(neck.rot),rotation::multiply(lift,world.rot));
}

// Java's skinned body, head and arms are siblings. Bedrock nests head
// and arms under body. Solve for the local pose exactly once to avoid
// inheriting the torso motion twice. All calculations use model pixels.
inline Result solveHands(std::span<Node const> input,int hierarchy,Pose const& pose,unsigned mask) {
    auto layout=identify(input,hierarchy);
    if (!pose.authored.any() || layout.kind==Kind::None || has(pose,Waist)) return {};
    for (size_t i=0;i<slots;++i) if (pose.authored[i]) {
        double limit=i%3==0 ? 128. : i%3==1 ? 36000. : 16.;
        for (auto value:pose.value[i])
            if (!std::isfinite(value) || std::abs(value)>limit) return {};
    }
    auto node=[&](Part p)->Node const& {return input[size_t(layout.index[p])];};
    auto rest=[&](Part p) {return read(node(p).rest);};
    Result r;
    r.layout=layout;
    auto write=[&](Part part,Transform const& value) {
        auto target=encode(value);
        auto const& before=node(part).live;
        // Preserve downstream hide masks, including a mask applied first.
        preserveMasks(part,before,target);
        r.target[part]=target;
        r.write.set(part);
    };
    if (has(pose,Root)) write(Root,chain(delta(pose,Root),rest(Root)));
    bool upper=has(pose,Body)||has(pose,Head)||has(pose,RightArm)||has(pose,LeftArm);
    if (upper) {
        auto upperPose=delta(pose,Body);
        auto waist=rest(Waist), body=rest(Body);
        // In the articulated rig the abdomen hangs from the actual waist.
        // Give it the same torso transform around the body pivot.
        if (layout.kind==Kind::Epic) {
            auto pivot=body.pos;
            for (double& x : pivot) x=-x;
            auto adjusted=chain(upperPose,Transform{pivot});
            for (size_t i=0;i<3;++i) adjusted.pos[i]+=waist.pos[i]+body.pos[i];
            waist=adjusted;
        } else body=chain(body,upperPose);
        write(Waist,waist); write(Body,body);
        for (auto p:{Head,RightArm,LeftArm}) {
            auto target=chain(rest(p),delta(pose,p));
            if (p==Head) {
                auto const& raw=node(Head).live;
                auto angles=pose.aim.apply(pose.get(Bone::Head,Component::Rotation),raw[3],raw[4]);
                target.rot=rotation::multiply(rest(p).rot,rotation::quat(angles));
            }
            if (layout.kind==Kind::Epic && p!=Head && pose.cartGrip>0.) {
                // Java's classic arm turns at (5,2,0) but its fist is
                // centered one pixel farther out. The articulated mesh
                // turns at its own center, with the bottom at model Y=12.
                // Preserve the Java fist center without changing joint lengths.
                double side=p==RightArm?-1.:1.;
                auto anchor=rest(p).pos;
                Vector shift{5.*side-anchor[0],2.-anchor[1],-anchor[2]};
                Vector local{side,anchor[1]-2.,0.};
                for (size_t k=0;k<3;++k) local[k]*=target.scale[k];
                auto delta=rotation::transform(target.rot,local);
                for (size_t k=0;k<3;++k) target.pos[k]+=pose.cartGrip*(shift[k]+delta[k]);
            }
            if (p!=Head && pose.crawlContact>0. && r.write[Root]) {
                auto neck=chain(chain(read(r.target[Root]),rest(Waist)),rest(Body));
                supportPalm(neck,target,layout.kind,p==LeftArm,pose.crawlContact);
            }
            if (!relative(upperPose,target)) return {};
            write(p,target);
        }
        if (layout.kind==Kind::Epic) for (auto p:{RightForearm,LeftForearm}) write(p,rest(p));
    }
    for (auto p:{RightLeg,LeftLeg}) if (has(pose,p)) {
        write(p,chain(rest(p),delta(pose,p)));
        if (layout.kind==Kind::Epic) {
            auto shin=p==RightLeg?RightShin:LeftShin;
            write(shin,rest(shin));
        }
    }
    for (auto p:{RightItem,LeftItem}) if (!(mask & (p==RightItem?1u:2u)) && has(pose,p)) {
        write(p,chain(rest(p),delta(pose,p)));
    }
    for (size_t i=0;i<Count;++i) if (r.write[i])
        for (float v:r.target[i]) if (!std::isfinite(v) || std::abs(v)>65536.f) return {};
    return r;
}
inline Result solve(std::span<Node const> input,int hierarchy,Pose const& pose,bool preserveSockets) {
    return solveHands(input,hierarchy,pose,preserveSockets?3u:0u);
}
} // namespace punchy_moves::body::rig
