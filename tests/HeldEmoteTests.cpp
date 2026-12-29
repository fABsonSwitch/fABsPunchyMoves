#include "MovesController.h"
#include "RigFixtures.h"
#include <cassert>
#include <iostream>
#include <fstream>
using namespace punchy_moves;
namespace r=body::rig;
static double deg(rotation::Q a,rotation::Q b) {
    return 360./std::numbers::pi*std::acos(std::clamp(std::abs(rotation::dot(a,b)),0.,1.));
}
int main(int argc,char** argv) {
    if (argc!=2) return 2;
    std::ifstream input(argv[1],std::ios::binary);
    auto bundle=parse(std::string((std::istreambuf_iterator<char>(input)),{}));
    auto rig=fixtures::skeleton(17);
    for (std::string id:{"shuuba_dance","cool_emote","hello","hello_b"}) {
        Controller live,idle;
        Sample s{}; s.actor=7; s.item="minecraft:diamond"; s.grounded=true;
        double maxima[7]{};
        unsigned active{},changed{},snaps{};
        for (int t=-24;t<=40;++t) {
            s.tick=t+100;s.emote.clear();
            auto prevIdle=idle.pose(bundle,s,0),nextIdle=idle.pose(bundle,s,1);
            if(t==0)s.emote=id;
            auto prevLive=live.pose(bundle,s,0),nextLive=live.pose(bundle,s,1);
            if(t<0) continue;
            if(!live.state().emote.empty()) ++active;
            for(double alpha:{.5,1.}) {
                auto a=mix(prevIdle,nextIdle,alpha),b=mix(prevLive,nextLive,alpha);
                auto native=r::solve(rig,fixtures::hierarchy,a,true),emote=r::solve(rig,fixtures::hierarchy,b,true);
                assert(native.write.any() && emote.write.any());
                assert(!emote.write[r::RightItem] && !emote.write[r::LeftItem]);
                double diff[7]{};
                size_t n=0;
                for (auto arm:{Bone::RightArm,Bone::LeftArm}) {
                    diff[n++]=deg(rotation::quat(a.get(arm,Component::Rotation)),rotation::quat(b.get(arm,Component::Rotation)));
                }
                for (auto part:{r::RightArm,r::LeftArm,r::RightLeg,r::LeftLeg,r::Head}) {
                    auto& rest=rig[native.layout.index[part]].rest;
                    diff[n++]=deg(r::read(native.write[part]?native.target[part]:rest).rot,r::read(emote.write[part]?emote.target[part]:rest).rot);
                }
                ++snaps;
                changed+=std::max(diff[2],diff[3])>1.;
                for (size_t j=0;j<n;++j) maxima[j]=std::max(maxima[j],diff[j]);
            }
        }
        std::cout<<id<<" active="<<active<<"/41 changed arms="<<changed<<"/"<<snaps<<" max pose R L, rig arms R L, legs R L, head (deg)";
        for(double v:maxima) std::cout<<" "<<v;
        std::cout<<std::endl;
        if (id=="shuuba_dance" && (active!=41 || changed<80 || std::max(maxima[2],maxima[3])<90)) return 1;
        if (changed<10 || std::max(maxima[2],maxima[3])<5) return 1;
    }
}
