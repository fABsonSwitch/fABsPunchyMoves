#include "MovesController.h"
#include "RigFixtures.h"
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
using namespace punchy_moves;
namespace r=punchy_moves::body::rig;
using Input=std::vector<r::Node>;
static unsigned checks{},frames{};
#define CHECK(a) do { ++checks; if (!(a)) { std::cerr << "failed line " << __LINE__ << " " << #a << "\n"; return 1; } } while (false)
int main() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    std::ios::sync_with_stdio(false);
    auto inputs=fixtures::skeletons();
    std::string bytes((std::istreambuf_iterator<char>(std::cin)),{});
    auto bundle=parse(bytes);
    Controller controller;
    Sample s;
    auto const& st=controller.state();
    Pose pose;
    auto step=[&](int count=1) {
        while (count-->0) {
            ++s.tick;
            pose=controller.pose(bundle,s,1.f);
            for (auto const& input:inputs) {
                auto result=r::solve(input,23,pose,false);
                if (!result.write.any()) {
                    std::cerr<<"rig solve failed tick="<<s.tick<<" base="<<st.locomotion<<" item="<<st.item<<"\n";
                    std::exit(1);
                }
                ++frames;
            }
        }
    };
    auto start=[&](std::string group="") {
        controller.reset(); s={}; s.group=group; step();
    };
    start();
    CHECK(st.locomotion=="idle" && st.steps==1);
    auto old=pose;
    s.forward=.215;
    step();
    CHECK(st.locomotion=="normal_forward");
    CHECK(std::abs(st.phase-.0625)<1.e-6);
    CHECK(controller.pose(bundle,s,0.f).value==old.value);
    CHECK(controller.pose(bundle,s,1.f).value==pose.value);
    CHECK(controller.pose(bundle,s,.5f).value==mix(old,pose,.5).value);
    CHECK(st.steps==2);
    s.sprint=true;
    step();
    CHECK(st.transition=="run_start_right");
    CHECK(st.motion==Motion::Sprinting && std::abs(st.phase-.0625-.05*1.5833334)<1.e-6);
    step(24);
    CHECK(st.sprint>.99);
    s.sprint=false; step(); CHECK(st.transition=="stop_running");
    // Back-to-back starts can hit the same walk phase. A resumed sprint on
    // landing must neither overlay a start nor consume the next foot.
    s.forward=0.; step(24);
    s.sprint=true; s.forward=.215; step(); CHECK(st.transition=="run_start_left");
    s.grounded=false; s.vertical=.32; step(3);
    s.grounded=true; s.vertical=0.; step(18); CHECK(st.transition.empty());
    s.sprint=false; s.forward=0.; step(24);
    s.sprint=true; s.forward=.215; step(); CHECK(st.transition=="run_start_right");
    s.sprint=false; step();
    s.crouch=true; double phase=st.phase;
    step(); CHECK(std::abs(st.crouch-.4)<1.e-6);
    CHECK(std::abs(st.phase-phase-.0375)<1.e-6);
    step(2); CHECK(st.crouch==1.);
    s.forward=0.; step(6); CHECK(st.locomotion=="sneaking");
    s.crouch=false; step(); CHECK(std::abs(st.crouch-.8)<1.e-6);
    step(5); CHECK(st.crouch==0.);
    s.right=-.15; step(8); CHECK(st.locomotion=="sidestep_left");
    s.right=.15; step(8); CHECK(st.locomotion=="sidestep_right");
    s.crawling=true; step(); CHECK(st.locomotion=="crawling_rightward");
    s.right=0; s.forward=-.15; step(10); CHECK(st.locomotion=="crawling_backward");
    start();
    s.grounded=false; s.vertical=.35; step(5); CHECK(st.locomotion=="jumping");
    s.grounded=true; s.vertical=0; step(); CHECK(st.transition=="jump-landing");
    s.grounded=false; s.vertical=-.4; s.fallDistance=5; step(); CHECK(st.fall==0.);
    s.projectedFall=5.25; s.vertical=-.05; step(); CHECK(st.fall==0.);
    s.vertical=-.4; step(); CHECK(st.locomotion=="legacy_review_falling");
    s.projectedFall=4.75; step(); CHECK(st.locomotion=="legacy_review_falling");
    s.vertical=-.73; step(); CHECK(st.locomotion=="free_fall");
    s.vertical=-.9; s.projectedFall=13; step(10); CHECK(st.transition=="fall_effect");
    s.grounded=true; s.vertical=s.projectedFall=s.fallDistance=0; step();
    CHECK(st.transition=="squash" && st.landing==1.);
    s.swimming=true; s.grounded=false; step();
    CHECK(st.locomotion=="swimming_overwater" && std::abs(st.swimTime-.0225)<1.e-6);
    s.underwater=true; s.forward=.2; s.sprint=true; step();
    CHECK(st.locomotion=="swimming_underwater" && std::abs(st.swimTime-.085)<1.e-6);
    s.vertical=.3; step(); CHECK(st.locomotion=="swimming_vertical");
    s.climbing=true; step(); CHECK(st.locomotion=="climbing_up");
    s.flying=true; step(); CHECK(st.locomotion=="creative_fly_pose");
    s.gliding=true; step(); CHECK(st.locomotion=="elytra_loop");
    s.vertical=-1.; step(6); CHECK(st.locomotion=="elytra_loop");
    s.forward=1.3; step(6); CHECK(st.locomotion=="elytra_intense_loop");
    {
        movement::Rules rules(bundle);
        movement::Glide g;
        Sample flight;
        flight.yaw=179.;
        g.tick(rules,flight,true,0.);
        CHECK(g.speed==0. && g.bank==0. && g.rotate.clip);
        flight.yaw=-179.;
        flight.mainRocket=true;
        g.tick(rules,flight,true,.9);
        CHECK(g.bank<0. && g.bank>-10. && g.hold.clip && !g.use.clip);
        auto prior=g.bank;
        flight.yaw=90.;
        flight.instant.group="FIREWORK";
        g.tick(rules,flight,true,1.5);
        CHECK(g.use.clip && g.bank>prior && g.bank<31.);
        auto boosted=g;
        auto baseline=g;
        baseline.hold={}; baseline.use={};
        Pose a,b;
        boosted.apply(a); baseline.apply(b);
        CHECK(a.value!=b.value);
        for(auto bone:{Bone::Root,Bone::Body,Bone::RightLeg,Bone::LeftLeg,Bone::LeftItem})
            for(auto c:{Component::Position,Component::Rotation,Component::Scale})
                CHECK(a.get(bone,c)==b.get(bone,c));
        flight.instant={};
        for (int i=0;i<100;++i) g.tick(rules,flight,true,1.5);
        CHECK(!g.use.clip && g.hold.clip && g.speed>.99);
        flight.mainRocket=false;
        for (int i=0;i<100;++i) g.tick(rules,flight,false,0.);
        CHECK(!g.hold.clip && !g.yawKnown && g.speed==0. && g.bank==0.);
        flight.yaw=-37.;g.tick(rules,flight,true,0.);
        CHECK(g.bank==0.);
    }
    s.riding="minecraft:oak_boat"; step(); CHECK(st.locomotion=="sit");
    s.riding="minecraft:nautilus"; step(); CHECK(st.locomotion=="sprint_nautilus");
    start("SWORD");
    s.attack=true; step(); CHECK(st.item=="sword_attack_1_right");
    step(); CHECK(st.item=="sword_attack_1_right");
    step(); CHECK(st.item=="sword_attack_2_right");
    s.attack=false; s.hurt=true; step();
    CHECK(st.reaction=="hurt_forward" && st.item=="sword_attack_2_right");
    s.hurt=false; s.mining=true; step(22);
    CHECK(st.item=="mine_right" && st.reaction.empty());
    s.mining=false; step(); CHECK(st.item.empty());
    s.group="TORCH"; s.item="minecraft:torch"; s.left=true; step();
    CHECK(st.held=="torch_item_in_pose_left" && !st.item.empty());
    step(30); CHECK(st.item.empty());
    s.group="LANTERN"; step(); CHECK(st.held=="lantern_animation_pose_left");
    start("BOW"); s.usingItem=true; step(2); CHECK(st.item=="bow_charge_right");
    s.usingItem=false; step(); CHECK(st.item.empty());
    s.usingItem=true; step(19); CHECK(st.item=="bow_charge_right");
    auto charged=pose;
    step(6); CHECK(st.item=="bow_charge_right" && pose.value!=charged.value);
    s.usingItem=false; step(); CHECK(st.item=="bow_shoot_right");
    step(24); CHECK(st.item.empty());
    for (bool left:{false,true}) {
        start("BOW");s.left=left;s.usingItem=true;step(73);
        auto hand=left?Bone::LeftItem:Bone::RightItem;
        auto rotation=pose.get(hand,Component::Rotation);
        unsigned changes{};
        for (unsigned i=0;i<20;++i) {
            step();
            auto next=pose.get(hand,Component::Rotation);
            changes+=rotation!=next;rotation=next;
        }
        CHECK(changes>=16);
        s.usingItem=false;step();
        CHECK(st.item==(left?"bow_shoot_left":"bow_shoot_right"));
    }
    start("BOW"); s.usingItem=true; step(30);
    s.group="SWORD"; s.usingItem=false; s.attack=true; step(); CHECK(st.item=="sword_attack_1_right");
    start("TRIDENT"); s.usingItem=true; s.left=true; step(9);
    CHECK(st.item=="trident_charge_left");
    s.usingItem=false; step(); CHECK(st.item.empty());
    s.usingItem=true; step(10);
    s.usingItem=false; step(); CHECK(st.item=="trident_throw_left");
    start("CROSSBOW"); CHECK(st.held=="crossbow_idle_right");
    s.usingItem=true; step(34); CHECK(st.item=="crossbow_charge_right");
    s.charged=true; step(); CHECK(st.item=="crossbow_charged_right");
    s.usingItem=false; step(); CHECK(st.held=="crossbow_charged_right" && st.item.empty());
    s.charged=false; step(); CHECK(st.item=="crossbow_shoot_right");
    step(17); CHECK(st.item.empty());
    start("SPEAR"); s.usingItem=true; step(21); CHECK(st.item=="spear");
    s.usingItem=false; step(); CHECK(st.item=="spear_lunge_var_1");
    start("MACE"); s.occupied=true; s.grounded=false; s.fallDistance=3.1;
    step(20); CHECK(st.item=="mace_charge_alt_right");
    s.attack=true; step(); CHECK(st.item=="mace_slam_alt_right");
    start("SHIELD"); s.shield=true; step(26); CHECK(st.item=="shield_blocking_right");
    s.hurt=true; step(); CHECK(st.reaction=="shield_impact_right");
    s.shield=false; s.hurt=false; step(); CHECK(st.item.empty());
    start("CONSUMABLE"); s.item="minecraft:potion"; s.usingItem=true;
    step(35); CHECK(st.item=="drink_right");
    s.item="minecraft:bread"; step(); CHECK(st.item=="eat_right");
    s.phase="drinking"; step(); CHECK(st.item=="drink_right");
    s.usingItem=false; step(); CHECK(st.item.empty());
    start("SPYGLASS"); s.usingItem=true; step(33); CHECK(st.item=="spy_glass_use_right");
    start("MAP"); s.pitch=56.; step(); CHECK(st.item=="map_pose");
    s.pitch=22.; step(); CHECK(st.item=="map_pose");
    s.pitch=15.; step(); CHECK(st.item.empty());
    start("FISHING_ROD"); s.usingItem=true; step(); CHECK(st.item=="fishing_rod_throw_right");
    s.usingItem=false; step(18); CHECK(st.item=="fishing_rod_cast_fish_torso_right");
    s.usingItem=true; step(); CHECK(st.item=="fishing_rod_cast_right");
    start("THROWABLE"); s.usingItem=true; step(); CHECK(st.item=="throw_throwable_right");
    step(22); CHECK(st.item.empty());
    start(); s.emote="hello"; step(); CHECK(st.emote=="hello_nleg");
    s.emote.clear(); s.forward=.02; step(); CHECK(st.emote.empty());
    s.forward=0; s.emote="hello_nleg"; step(); CHECK(st.emote=="hello_nleg");
    s.attack=true; step(); CHECK(st.item=="punch_right" && st.emote.empty());
    s.foreign=true;
    CHECK(controller.pose(bundle,s,.5f).authored.none() && st.steps==0);
    s.foreign=false; s.attack=false; s.emote="mine_right"; step(); CHECK(st.emote.empty());
    s.emote="hello"; s.directionMagnitude=.06; step(); CHECK(st.emote.empty());
    s.directionMagnitude=0.; s.usingItem=true; step(); CHECK(st.emote.empty());
    s.usingItem=false; s.hurt=true; s.hurtBackward=true; step();
    CHECK(st.emote.empty() && st.reaction=="hurt_backward");
    s.hurt=false; s.emote.clear(); s.actor=1; step(); CHECK(st.steps==1 && st.reaction.empty());
    s.dimension=1; step(); CHECK(st.steps==1);
    s.tick-=12; step(); CHECK(st.steps==1);
    s.tick+=2; step(); CHECK(st.steps==4);
    s.tick+=9; step(); CHECK(st.steps==1);
    s.forward=std::numeric_limits<double>::infinity(); step(0);
    CHECK(controller.pose(bundle,s,1.f).authored.none() && st.steps==0);
    std::cout<<"PASS "<<checks<<" assertions, "<<frames<<" stock and Epic rig solutions\n";
}
