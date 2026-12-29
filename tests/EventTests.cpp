#include "MovesEvents.h"
#include "MovesController.h"
#include <cassert>
#include <fstream>
#include <iostream>
using namespace punchy_moves;

int main() {
    events::Queue q;
    auto user=events::User{0x800abcdef123ULL,14,3,8};
    auto edge=events::Edge{user,40,2,"minecraft:snowball",false,true,true};
    auto take=[&](std::string_view held="minecraft:snowball",int tick=41,bool left=false,bool muted=false) {
        Sample s;
        s.actor=user.actor;s.dimension=3;s.tick=tick;s.gliding=true;
        q.take(s,0,user.level,user.slot,left?"":held,2,left?held:"",2,muted);
        return s;
    };
    for (int i=0;i<9;++i) {
        auto event=edge;
        switch (i) {
        case 0: ++event.user.actor;break;
        case 1: ++event.user.dimension;break;
        case 2: ++event.user.level;break;
        case 3: ++event.user.slot;break;
        case 4: ++event.aux;break;
        case 5: event.tick=42;break;
        case 6: event.tick=37;break;
        case 7: event.tick=-1;break;
        case 8: event.id="minecraft:ice";break;
        }
        q.record(0,event,true);
        assert(take().instant.group.empty());
    }
    for (bool left:{false,true}) {
        auto event=edge;event.left=left;
        q.record(0,event,false);assert(take(event.id,41,left).instant.group.empty());
        q.record(0,event,true);assert(take(event.id,41,left,true).instant.group.empty());
        q.record(0,event,true);assert(take("minecraft:iron_sword",41,left).instant.group.empty());
        q.record(0,event,true);q.reset();assert(take(event.id,41,left).instant.group.empty());
        q.record(0,event,true);q.record(0,event,true);
        auto shot=take("",41,left);
        assert(shot.instant.group=="THROWABLE" && shot.instant.left==left && shot.instant.occupied);
        assert(take("",41,left).instant.group.empty());
        q.record(0,event,false,true);
        q.confirm(0,user,41,"minecraft:ender_pearl");
        assert(take(event.id,41,left).instant.group.empty());
        q.confirm(0,user,42,event.id);
        assert(take(event.id,42,left).instant.group=="THROWABLE");
        event.id="minecraft:firework_rocket";
        q.record(0,event,false,true);q.confirm(0,user,41,event.id);
        assert(take(event.id,41,left).instant.group=="FIREWORK");
        event.id="minecraft:shield";
        q.record(0,event,true);auto broken=take("",41,left);
        assert(broken.brokenShield && broken.brokenLeft==left && !take("",42,left).brokenShield);
        q.record(0,event,true);assert(!take("minecraft:stone",41,left).brokenShield);
    }
    std::ifstream file("animations.bundle",std::ios::binary);
    if (file) {
        std::string data;std::getline(file,data);
        auto pack=parse(data);
        unsigned cases{};
        for (auto id:{"minecraft:snowball","minecraft:flint_and_steel","minecraft:shears",
                       "minecraft:bucket","minecraft:water_bucket","minecraft:shield"})
        for (bool left:{false,true}) for (bool occupied:{false,true}) {
            auto event=edge;event.id=id;event.left=left;event.occupied=occupied;
            q.record(0,event,true);
            auto s=take(id,41,left);
            Controller c;
            auto pose=c.pose(pack,s,1);
            bool shield=event.id=="minecraft:shield";
            auto a=action(pack,{shield?"SHIELD":s.instant.group,shield?"shield_break":"use",
                                left?Hand::Left:Hand::Right,occupied});
            assert(a && pose.authored.any());
            assert((shield?c.state().reaction:c.state().item)==a->clip->id);
            auto old=pose;
            assert(c.pose(pack,s,1).value==old.value);
            s.tick+=4;s.instant={};s.brokenShield=false;
            c.pose(pack,s,1);assert(c.state().steps==5);
            ++cases;
        }
        std::cout<<"PASS "<<cases<<" accepted actions and shield breaks. ";
    }
    std::cout<<"Event identity, rejection, duplicate and Creative confirmation checks passed\n";
}
