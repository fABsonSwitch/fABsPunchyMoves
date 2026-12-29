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
    // A held pose can overwrite both animated arms. Compare each visible
    // gesture with the same gesture from the unoccupied controller.
    unsigned matched=0,restored=0,guarded=0;
    for (auto id:{"hello","hello_b","cool_emote","shuuba_dance"}) {
        for (auto group:{"AXE","SHOVEL","SPEAR","LANTERN","TORCH","MACE","TRIDENT","FISHING_ROD",
                         "EMPTY_BUCKET","FILLED_BUCKET","FLINT","SHEARS","THROWABLE"}) {
            Controller equipped,plain;
            Sample hand{},empty{};
            hand.group=group;
            for (int t=0;t<27;++t) {
                hand.tick=empty.tick=t;
                if (t==12) hand.emote=empty.emote=id;
                if (t==13) hand.emote=empty.emote="";
                if (t>=23) hand.forward=empty.forward=.15;
                auto a=equipped.pose(bundle,hand,1.f),b=plain.pose(bundle,empty,1.f);
                if (t==11) assert(!equipped.state().held.empty());
                if (t>=16 && t<23) {
                    assert(!equipped.state().emote.empty() && equipped.emotePlaying());
                    assert(a.authored==b.authored && a.value==b.value);
                    assert(equipped.state().held.empty());
                    ++matched;
                }
                if (t==26) {
                    assert(!equipped.emotePlaying() && equipped.state().emote.empty() && !equipped.state().held.empty());
                    ++restored;
                }
            }
        }
    }
    for (auto group:{"LANTERN","TORCH","AXE","CROSSBOW"}) {
        for (unsigned state=0;state<6;++state) {
            Controller equipped,plain;
            Sample hand{},empty{};
            hand.group=group;
            for (int t=0;t<12;++t) {
                hand.tick=empty.tick=t;
                if (t==6) {
                    hand.grounded=empty.grounded=state>=4;
                    hand.gliding=empty.gliding=state==0;
                    hand.flying=empty.flying=state==1;
                    hand.swimming=empty.swimming=state==2;
                    hand.climbing=empty.climbing=state==3;
                    hand.wading=empty.wading=state==4;
                    hand.fence=empty.fence=state==5;
                }
                auto a=equipped.pose(bundle,hand,1.f),b=plain.pose(bundle,empty,1.f);
                if (t>=6) {
                    assert(equipped.state().held.empty());
                    assert(a.authored==b.authored && a.value==b.value);
                    ++guarded;
                }
            }
        }
    }
    std::cout<<"PASS "<<matched<<" held emote poses, "<<restored<<" resumed poses, "<<guarded<<" movement poses\n";
}
