#include "RigFixtures.h"
#include <cassert>
#include <iostream>
#include <numeric>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
using namespace punchy_moves;
namespace r=punchy_moves::body::rig;
using Input=std::vector<r::Node>;

static bool close(Vector const& a,Vector const& b) {
    for (size_t i=0;i<3;++i) if (std::abs(a[i]-b[i])>2.e-4) return false;
    return true;
}
static bool close(r::Transform const& a,r::Transform const& b) {
    return close(a.pos,b.pos) && close(a.scale,b.scale) && std::abs(std::abs(rotation::dot(a.rot,b.rot))-1.)<1.e-4;
}
static void checkRig(Input const& input) {
    auto kind=input.size()==75 ? r::Kind::Epic : r::Kind::Stock;
    auto layout=r::identify(input,23);
    assert(layout.kind==kind);
    auto idx=[&](r::Part part){return size_t(layout.index[part]);};
    auto rest=[&](r::Part part){return r::read(input[idx(part)].rest);};
    auto invalid=[&](Input const& v){assert(r::identify(v,23).kind==r::Kind::None);};
    Input t=input;
    t[idx(r::RightArm)].parent=layout.index[r::LeftArm]; invalid(t);
    t=input; t[idx(r::Root)].hierarchy=44; invalid(t);
    t=input; t[idx(r::Body)].rest[0]=1; invalid(t);
    t=input; t[idx(r::Head)].live[5]=std::numeric_limits<float>::infinity(); invalid(t);
    t=input; t[idx(r::RightArm)].name="leftArm"; invalid(t);
    t=input; t[idx(r::RightItem)].name="unknown"; invalid(t);
    t=input; t.pop_back(); invalid(t);
    t=input;
    for(auto& n:t) n.parent=-2;
    assert(r::identify(t,23).kind==kind);
    Pose pose;
    pose.set(slot(Bone::Body,Component::Rotation),{34,-25,15});
    pose.set(slot(Bone::Body,Component::Position),{1,2,3});
    pose.set(slot(Bone::RightArm,Component::Rotation),{90,8,12});
    pose.set(slot(Bone::RightArm,Component::Position),{2,3,-2});
    pose.set(slot(Bone::RightItem,Component::Rotation),{42,22,20});
    pose.set(slot(Bone::RightItem,Component::Position),{2,1,-1});
    pose.set(slot(Bone::LeftItem,Component::Rotation),{10,5,0});
    pose.set(slot(Bone::LeftLeg,Component::Rotation),{29,6,3});
    auto result=r::solve(input,23,pose,false);
    assert(result.layout.kind==kind && result.write[r::RightItem] && result.write[r::LeftItem]);
    auto actual=[&](r::Part part){return result.write[part]?r::read(result.target[part]):rest(part);};
    auto body=r::chain(actual(r::Waist),actual(r::Body));
    auto neutral=r::chain(rest(r::Waist),rest(r::Body));
    auto target=neutral;
    target.pos[0]+=1;target.pos[1]-=2;target.pos[2]+=3;
    target.rot=rotation::quat({34,-25,15});
    assert(close(body,target));
    auto arm=r::chain(body,actual(r::RightArm));
    auto expected=r::chain(neutral,rest(r::RightArm));
    expected.pos[0]+=2;expected.pos[1]-=3;expected.pos[2]-=2;
    expected.rot=rotation::quat({90,8,12});
    assert(close(arm,expected));
    assert(close(r::chain(body,actual(r::Head)),neutral));
    auto wrist=kind==r::Kind::Epic?r::chain(arm,actual(r::RightForearm)):arm;
    auto wanted=kind==r::Kind::Epic?r::chain(expected,rest(r::RightForearm)):expected;
    auto local=rest(r::RightItem);local.pos[0]+=2; local.pos[1]-=1;local.pos[2]-=1;
    local.rot=rotation::quat({42,22,20});
    assert(close(r::chain(wrist,actual(r::RightItem)),r::chain(wanted,local)));
    for (unsigned mask=0;mask<4;++mask) {
        auto split=r::solveHands(input,23,pose,mask);
        assert(split.write[r::RightItem]==!(mask&1u) && split.write[r::LeftItem]==!(mask&2u));
        assert(split.write[r::RightArm] && split.write[r::LeftLeg]);
    }
    auto protectedPose=r::solve(input,23,pose,true);
    assert(!protectedPose.write[r::LeftItem] && !protectedPose.write[r::RightItem]);
    assert(protectedPose.write[r::RightArm] && protectedPose.write[r::LeftLeg]);
    t=input;t[idx(r::LeftLeg)].live[6]=0.f;
    auto masked=r::solve(t,23,pose,true);
    assert(masked.write[r::LeftLeg] && masked.target[r::LeftLeg][6]==0);
    // A fully replaced leg retains its hidden scales without invalidating
    // the player rig or shrinking the pivot offset used for cloth pins.
    for (auto leg:{r::LeftLeg,r::RightLeg}) {
        auto adjusted=pose;
        adjusted.set(slot(leg==r::LeftLeg?Bone::LeftLeg:Bone::RightLeg,Component::Position),{2.,3.,1.});
        auto plain=r::solve(input,23,adjusted,false);
        for (bool early:{false,true}) {
            t=input;
            auto& node=t[idx(leg)];
            for (int j=6;j<9;++j) {
                if (early) node.rest[j]=1.f/4096.f;
                node.live[j]=(early?1.f/4096.f:1.f/16384.f)*float(j-5);
            }
            if (early) invalid(t);
            r::normalizeLegRest(node);
            auto solved=r::solve(t,23,adjusted,false);
            assert(solved.layout.kind==kind && solved.write[leg]);
            assert(solved.target[r::RightArm]==plain.target[r::RightArm]);
            assert(solved.target[r::RightItem]==plain.target[r::RightItem]);
            auto refresh=plain.target[leg];
            r::preserveMasks(leg,node.live,refresh);
            for (int j=0;j<9;++j) {
                auto channelValue=j<6?plain.target[leg][j]:node.live[j];
                assert(solved.target[leg][j]==channelValue && refresh[j]==channelValue);
            }
        }
    }
    for (auto part:{r::LeftArm,r::RightLeg,r::Body}) {
        t=input;
        auto& node=t[idx(part)];
        for (int j=6;j<9;++j) node.rest[j]=node.live[j]=1.f/4096.f;
        if (part==r::RightLeg) node.rest[8]=1.f;
        r::normalizeLegRest(node);
        invalid(t);
    }

    Pose bad=pose;
    bad.set(slot(Bone::Body,Component::Scale),{1,0,1});
    assert(!r::solve(input,23,bad,false).write.any());
    bad=pose; bad.set(slot(Bone::Waist,Component::Position),{1,2,3});
    assert(!r::solve(input,23,bad,false).write.any());
    bad=pose;bad.set(slot(Bone::Head,Component::Rotation),{NAN,0,0});
    assert(!r::solve(input,23,bad,false).write.any());
    assert(!r::solve(input,23,Pose{},false).write.any());
}
int main() {
    r::Raw cape{2,-3,8,21,6,4,0,0,0};
    auto pinned=r::pinCape(cape,{0,0,3,0,0,0,1,1,1});
    assert((pinned==r::Raw{0,0,3,21,6,4,0,0,0}));
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    std::ios::sync_with_stdio(false);
    auto rigs=fixtures::skeletons();
    for (auto const& rig:rigs) checkRig(rig);
    std::string bytes((std::istreambuf_iterator<char>(std::cin)),{});
    if (bytes.empty()) {
        std::cout<<"PASS "<<rigs.size()<<" synthetic rigs and socket invariants\n";
        return 0;
    }
    auto bundle=parse(bytes);
    size_t frames{}, socketCases{};
    for (auto const& input:rigs) {
        for (auto const& [id,c]:bundle.clips) {
            for (double f:{0.,.17,.5,.83,1.}) {
                auto pose=sample(c,length(c)*f,false,false,true);
                modelSpace(pose,id=="idle");
                auto result=r::solve(input,23,pose,false);
                if (!result.write.any()) {
                    std::cerr<<"Failed to solve "<<id<<" at "<<f<<" on "<<input.size()<<" joints\n";
                    return 1;
                }
                for (auto item:{r::RightItem,r::LeftItem}) if (result.write[item]) ++socketCases;
                ++frames;
            }
        }
    }
    assert(rigs.size()==8 && frames==273*5*8 && socketCases>0);
    std::cout<<"PASS "<<rigs.size()<<" synthetic rigs, "<<frames<<" solves, "<<socketCases<<" item tracks\n";
}
